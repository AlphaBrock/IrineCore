

///////////////////////////////////////////////////////////////////
//	INCLUDE
///////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "TimeSet.h"
#include <time.h>
#include "CommonMacros.h"
#include "BaseSet.h"
#include "DebugUtil.h"
#include "SafeStringMacros.h"

#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif

///////////////////////////////////////////////////////////////////
//	IMPLEMENTATION
///////////////////////////////////////////////////////////////////

namespace
{
	// Match MSVC CRT _mktime32/_mktime64/_mkgmtime32/_mkgmtime64 contract on Linux LP64:
	// pre-1970 (including all-zero SQL NULL dates) and out-of-range dates must return -1.
	inline __time32_t IrineMktime32(tm* lpTm)
	{
		if (!lpTm || lpTm->tm_year < 70)
			return static_cast<__time32_t>(-1);
		__time64_t t = ::_mktime64(lpTm);
		if (t < 0 || t > DF_TIME32_MAX)
			return static_cast<__time32_t>(-1);
		return static_cast<__time32_t>(t);
	}

	inline __time64_t IrineMktime64(tm* lpTm)
	{
		if (!lpTm || lpTm->tm_year < 70)
			return static_cast<__time64_t>(-1);
		__time64_t t = ::_mktime64(lpTm);
		if (t < 0 || t > DF_TIME64_MAX)
			return static_cast<__time64_t>(-1);
		return t;
	}

	inline __time32_t IrineMkgmtime32(tm* lpTm)
	{
		if (!lpTm || lpTm->tm_year < 70)
			return static_cast<__time32_t>(-1);
		__time64_t t = ::_mkgmtime64(lpTm);
		if (t < 0 || t > DF_TIME32_MAX)
			return static_cast<__time32_t>(-1);
		return static_cast<__time32_t>(t);
	}

	inline __time64_t IrineMkgmtime64(tm* lpTm)
	{
		if (!lpTm || lpTm->tm_year < 70)
			return static_cast<__time64_t>(-1);
		__time64_t t = ::_mkgmtime64(lpTm);
		if (t < 0 || t > DF_TIME64_MAX)
			return static_cast<__time64_t>(-1);
		return t;
	}
}

//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::CTimeSet
//*---------------------------------------------------------------
// DESC : Constructor
// PARM : N/A
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
CTimeSet::CTimeSet()
{
	Reset();
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::CTimeSet
//*---------------------------------------------------------------
// DESC : Constructor
// PARM : N/A
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
CTimeSet::CTimeSet(WORD wYear, WORD wMonth, WORD wDay, WORD wHour, WORD wMinute, WORD wSecond)
{
	Set(wYear, wMonth, wDay, wHour, wMinute,wSecond);
}


CTimeSet::CTimeSet(const __time32_t& pTime, bool pIsLocal)
{
	Set(pTime, pIsLocal);
}


CTimeSet::CTimeSet(const __time64_t& pTime, bool pIsLocal)
{
	Set(pTime, pIsLocal);
}

CTimeSet::CTimeSet(const char* szTime, bool pIsLocal)
{
	if (!szTime || !szTime[0])
	{
		Reset();
		return;
	}

	char szYear[5]	= {0,};
	char szMonth[3]	= {0,};
	char szDay[3]	= {0,};
	char szHour[3]	= {0,};
	char szMin[3]	= {0,};

	int nYear	= 0;
	int nMonth	= 0;
	int nDay	= 0;
	int nHour	= 0;
	int nMin	= 0;

	sscanf_s (szTime, "%4s%2s%2s%2s%2s", 
				szYear, sizeof(szYear),
				szMonth, sizeof(szMonth),
				szDay, sizeof(szDay),
				szHour, sizeof(szHour),
				szMin, sizeof(szMin));

	nYear	= atoi (szYear);
	nMonth	= atoi (szMonth);
	nDay	= atoi (szDay);
	nHour	= atoi (szHour);
	nMin	= atoi (szMin);

	Set (nYear, nMonth, nDay, nHour, nMin, 0);
}

//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::CTimeSet
//*---------------------------------------------------------------
// DESC : Constructor
// PARM : N/A
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
CTimeSet::CTimeSet(const FILETIME& stTime)
{
	Set(stTime);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::CTimeSet
//*---------------------------------------------------------------
// DESC : Constructor
// PARM : N/A
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
CTimeSet::CTimeSet(const SYSTEMTIME& stTime)
{
	Set(stTime);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::CTimeSet
//*---------------------------------------------------------------
// DESC : Constructor
// PARM : N/A
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
CTimeSet::CTimeSet(const DBTIMESTAMP& stTime)
{
	Set(stTime);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::Reset
//*---------------------------------------------------------------
// DESC : Reset time object info (set to current time)
// PARM : N/A
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
VOID CTimeSet::Reset()
{
	::GetLocalTime(&m_stLocalTime);
	memset(&m_stDbTimeStamp, 0, sizeof(m_stDbTimeStamp));
	memset(&m_DBTimeStampStruct, 0, sizeof(m_DBTimeStampStruct));
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::Set
//*---------------------------------------------------------------
// DESC : Set time info
// PARM : 1 . wYear - Year
//			2 . wMonth - month
//			3 . wDay - Day
//			4. wHour - Hour
//			5. wMinute - Minute
//			6. wSecond - Second
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
VOID CTimeSet::Set(WORD wYear, WORD wMonth, WORD wDay, WORD wHour, WORD wMinute,WORD wSecond)
{
	m_stLocalTime.wYear = wYear;
	m_stLocalTime.wMonth = wMonth;
	m_stLocalTime.wDay = wDay;
	m_stLocalTime.wDayOfWeek = 0;
	m_stLocalTime.wHour = wHour;
	m_stLocalTime.wMinute = wMinute;
	m_stLocalTime.wSecond = wSecond;
	m_stLocalTime.wMilliseconds = 0;
}

VOID CTimeSet::Set(const __time32_t& pTime, bool pIsLocal)
{
	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	if (pIsLocal) {
		ConvertTimeT32ToTm_LC(pTime, &stTm);
	}
	else {
		ConvertTimeT32ToTm_GM(pTime, &stTm);
	}

	m_stLocalTime.wYear = stTm.tm_year;
	m_stLocalTime.wMonth = stTm.tm_mon;
	m_stLocalTime.wDay = stTm.tm_mday;
	m_stLocalTime.wDayOfWeek = 0;
	m_stLocalTime.wHour = stTm.tm_hour;
	m_stLocalTime.wMinute = stTm.tm_min;
	m_stLocalTime.wSecond = stTm.tm_sec;
	m_stLocalTime.wMilliseconds = 0;
}

VOID CTimeSet::Set(const __time64_t& pTime, bool pIsLocal)
{
	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	if (pIsLocal) {
		ConvertTimeT64ToTm_LC(pTime, &stTm);
	}
	else {
		ConvertTimeT64ToTm_GM(pTime, &stTm);
	}

	m_stLocalTime.wYear = stTm.tm_year;
	m_stLocalTime.wMonth = stTm.tm_mon;
	m_stLocalTime.wDay = stTm.tm_mday;
	m_stLocalTime.wDayOfWeek = 0;
	m_stLocalTime.wHour = stTm.tm_hour;
	m_stLocalTime.wMinute = stTm.tm_min;
	m_stLocalTime.wSecond = stTm.tm_sec;
	m_stLocalTime.wMilliseconds = 0;
}

//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::Set
//*---------------------------------------------------------------
// DESC : Set time info
// PARM : 1 . stTime - FILETIME time info
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
VOID CTimeSet::Set(const FILETIME& stTime)
{
	FILETIME stFileTime;
	::FileTimeToLocalFileTime(&stTime, &stFileTime);
	::FileTimeToSystemTime(&stFileTime, &m_stLocalTime);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::Set
//*---------------------------------------------------------------
// DESC : Set time info
// PARM : 1 . stTime - SYSTEMTIME time info
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
VOID CTimeSet::Set(const SYSTEMTIME& stTime)
{
	m_stLocalTime = stTime;
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::Set
//*---------------------------------------------------------------
// DESC : Set time info
// PARM : 1 . stTime - DBTIMESTAMP time info
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
VOID CTimeSet::Set(const DBTIMESTAMP& stTime)
{
	FILETIME stFileTime;

	ConvertDbTimeStampToFileTime(&stTime, &stFileTime);
	::FileTimeToSystemTime(&stFileTime, &m_stLocalTime);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::GetTimeTo
//*---------------------------------------------------------------
// DESC : Return remaining seconds from the time set in the current object to the specific time passed as argument
// PARM : 1 . eDayOfWeek - Day of week
//			2 . wHour - hour
//			3 . wMinute - Minute
//			4. wSecond - Second
// RETV : remaining seconds until the specified time passed as argument
// PRGM : B4nFter
//*---------------------------------------------------------------
DWORD CTimeSet::GetTimeTo(EF_DAYOFWEEK eDayOfWeek, WORD wHour, WORD wMinute, WORD wSecond)
{
	DN_ASSERT((EV_DAYOFWEEK_SUN <= eDayOfWeek) && (eDayOfWeek <= EV_DAYOFWEEK_SAT),	"Invalid!");
	DN_ASSERT(wHour < 24,	"Invalid!");
	DN_ASSERT(wMinute < 60,	"Invalid!");
	DN_ASSERT(wSecond < 60,	"Invalid!");

	DWORD dwCurSec = (m_stLocalTime.wSecond) + (m_stLocalTime.wMinute*60) + (m_stLocalTime.wHour*60*60) + (m_stLocalTime.wDayOfWeek*60*60*24);
	DWORD dwArgSec = (wSecond) + (wMinute*60) + (wHour*60*60) + (eDayOfWeek*60*60*24);

	if (dwCurSec < dwArgSec) {
		return((dwArgSec-dwCurSec)*1000);
	}
	else if (dwArgSec < dwCurSec) {
		return((7*24*60*60 - dwCurSec + dwArgSec)*1000);
	}
	else {
		return (0);
	}
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::GetTimeTo
//*---------------------------------------------------------------
// DESC : Return remaining seconds from the time set in the current object to the specific time passed as argument
// PARM : 1 . wHour - Hour
//			2 . wMinute - minute
//			3 . wSecond - Second
// RETV : remaining seconds until the specified time passed as argument
// PRGM : B4nFter
//*---------------------------------------------------------------
DWORD CTimeSet::GetTimeTo(WORD wHour, WORD wMinute, WORD wSecond)
{
	DN_ASSERT(wHour < 24,	"Invalid!");
	DN_ASSERT(wMinute < 60,	"Invalid!");
	DN_ASSERT(wSecond < 60,	"Invalid!");

	DWORD dwCurSec = (m_stLocalTime.wSecond) + (m_stLocalTime.wMinute*60) + (m_stLocalTime.wHour*60*60);
	DWORD dwArgSec = (wSecond) + (wMinute*60) + (wHour*60*60);
	
	if (dwCurSec < dwArgSec) {
		return((dwArgSec-dwCurSec)*1000);
	}
	else if (dwArgSec < dwCurSec) {
		return((24*60*60 - dwCurSec + dwArgSec)*1000);
	}
	else {
		return (0);
	}
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::GetTimeTo
//*---------------------------------------------------------------
// DESC : Return remaining seconds from the time set in the current object to the specific time passed as argument
// PARM : 1 . wMinute - Minute
//			2 . wSecond - second
// RETV : remaining seconds until the specified time passed as argument
// PRGM : B4nFter
//*---------------------------------------------------------------
DWORD CTimeSet::GetTimeTo(WORD wMinute, WORD wSecond)
{
	DN_ASSERT(wMinute < 60,	"Invalid!");
	DN_ASSERT(wSecond < 60,	"Invalid!");

	DWORD dwCurSec = (m_stLocalTime.wSecond) + (m_stLocalTime.wMinute*60);
	DWORD dwArgSec = (wSecond) + (wMinute*60);

	if (dwCurSec < dwArgSec) {
		return((dwArgSec-dwCurSec)*1000);
	}
	else if (dwArgSec < dwCurSec) {
		return((60*60 - dwCurSec + dwArgSec)*1000);
	}
	else {
		return (0);
	}
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::CompareFileTime
//*---------------------------------------------------------------
// DESC : Return which of two FILETIME values is greater
// PARM : 1 . stFileTime1 - FILETIME time info 1
//			2 . stFileTime2 - FILETIME time info 2
// RETV : -1 : stFileTime1 is greater / 0 : both equal / 1 : stFileTime2 is greater
// PRGM : B4nFter
//*---------------------------------------------------------------
INT CTimeSet::CompareFileTime(const FILETIME& stFileTime1, const FILETIME& stFileTime2)
{
	return(::CompareFileTime(&stFileTime1, &stFileTime2));
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::CheckIntegrity
//*---------------------------------------------------------------
// DESC : Check integrity of object's current time info
// PARM : N/A
// RETV : TRUE - success / FALSE - failure
// PRGM : B4nFter
//*---------------------------------------------------------------
BOOL CTimeSet::CheckIntegrity()
{
	if (!m_stLocalTime.wMonth || m_stLocalTime.wMonth > 12) { return FALSE; }
	if (m_stLocalTime.wDayOfWeek  > 6) { return FALSE; }
	if (!m_stLocalTime.wDay || m_stLocalTime.wDay > 31) { return FALSE; }
	if (m_stLocalTime.wHour > 24) { return FALSE; }
	if (m_stLocalTime.wMinute > 60) { return FALSE; }
	if (m_stLocalTime.wSecond > 60) { return FALSE; }
	if (m_stLocalTime.wMilliseconds > 999) { return FALSE; }
	return TRUE;
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::AddSecond
//*---------------------------------------------------------------
// DESC : Add N seconds to the time info of the current object
// PARM : 1 . i64Second - Seconds (+/-)
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
VOID CTimeSet::AddSecond(INT64 i64Second)
{
	DN_ASSERT(0 != i64Second,	"Invalid!");

	FILETIME stFileTime;
	::SystemTimeToFileTime(&m_stLocalTime, &stFileTime);
	ULARGE_INTEGER uValue;
	uValue.LowPart = stFileTime.dwLowDateTime;
	uValue.HighPart = stFileTime.dwHighDateTime;
	uValue.QuadPart += (i64Second * 10000000);		// Convert to 100-nanosecond units
	stFileTime.dwLowDateTime = uValue.LowPart;
	stFileTime.dwHighDateTime = uValue.HighPart;
	::FileTimeToSystemTime(&stFileTime, &m_stLocalTime);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::operator-
//*---------------------------------------------------------------
// DESC : Subtract another time object's time info from the current object's time info
// PARM : 1 . Time - Time object
// RETV : time info of other object subtracted from current object (unit: seconds)
// PRGM : B4nFter
//*---------------------------------------------------------------
INT64 CTimeSet::operator-(const CTimeSet& pTime) const
{
	FILETIME stFileTime;

	::SystemTimeToFileTime(&m_stLocalTime, &stFileTime);
	LARGE_INTEGER lValue1;
	lValue1.LowPart	= stFileTime.dwLowDateTime;
	lValue1.HighPart	= static_cast<LONG>(stFileTime.dwHighDateTime);

	::SystemTimeToFileTime(&pTime.m_stLocalTime, &stFileTime);
	LARGE_INTEGER lValue2;
	lValue2.LowPart = stFileTime.dwLowDateTime;
	lValue2.HighPart = static_cast<LONG>(stFileTime.dwHighDateTime);

	lValue1.QuadPart /= 10000000;	// Convert 100-nanosecond units to seconds.
	lValue2.QuadPart /= 10000000;
	return(static_cast<INT64>(lValue1.QuadPart - lValue2.QuadPart));
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::GetTimeT32_LC
//*---------------------------------------------------------------
// DESC : Convert current time info to __time32_t time info
// PARM : N/A
// RETV : __time32_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mktime32(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
__time32_t CTimeSet::GetTimeT32_LC() const
{
	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	stTm.tm_year	= m_stLocalTime.wYear - DF_TM_YEAR_EPOCH;
	stTm.tm_mon		= m_stLocalTime.wMonth - 1;
	stTm.tm_mday	= m_stLocalTime.wDay;
	stTm.tm_hour	= m_stLocalTime.wHour;
	stTm.tm_min		= m_stLocalTime.wMinute;
	stTm.tm_sec		= m_stLocalTime.wSecond;
	stTm.tm_isdst = 0;

	return IrineMktime32(&stTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::GetTimeT64_LC
//*---------------------------------------------------------------
// DESC : Convert current time info to __time64_t time info
// PARM : N/A
// RETV : __time64_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mktime64(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
__time64_t CTimeSet::GetTimeT64_LC() const
{
	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	stTm.tm_year	= m_stLocalTime.wYear - DF_TM_YEAR_EPOCH;
	stTm.tm_mon		= m_stLocalTime.wMonth - 1;
	stTm.tm_mday	= m_stLocalTime.wDay;
	stTm.tm_hour	= m_stLocalTime.wHour;
	stTm.tm_min		= m_stLocalTime.wMinute;
	stTm.tm_sec		= m_stLocalTime.wSecond;
	stTm.tm_isdst = 0;
	return IrineMktime64(&stTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::GetTimeT32_GM
//*---------------------------------------------------------------
// DESC : Convert current time info to __time32_t time info
// PARM : N/A
// RETV : __time32_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mkgmtime32(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
__time32_t CTimeSet::GetTimeT32_GM() const
{
	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	stTm.tm_year	= m_stLocalTime.wYear - DF_TM_YEAR_EPOCH;
	stTm.tm_mon		= m_stLocalTime.wMonth - 1;
	stTm.tm_mday	= m_stLocalTime.wDay;
	stTm.tm_hour	= m_stLocalTime.wHour;
	stTm.tm_min		= m_stLocalTime.wMinute;
	stTm.tm_sec		= m_stLocalTime.wSecond;
	stTm.tm_isdst = 0;

	return IrineMkgmtime32(&stTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::GetTimeT64_GM
//*---------------------------------------------------------------
// DESC : Convert current time info to __time64_t time info
// PARM : N/A
// RETV : __time64_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mkgmtime64(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
__time64_t CTimeSet::GetTimeT64_GM() const
{
	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	stTm.tm_year	= m_stLocalTime.wYear - DF_TM_YEAR_EPOCH;
	stTm.tm_mon		= m_stLocalTime.wMonth - 1;
	stTm.tm_mday	= m_stLocalTime.wDay;
	stTm.tm_hour	= m_stLocalTime.wHour;
	stTm.tm_min		= m_stLocalTime.wMinute;
	stTm.tm_sec		= m_stLocalTime.wSecond;
	stTm.tm_isdst = 0;

	return IrineMkgmtime64(&stTm);
}


TIMESTAMP_STRUCT& CTimeSet::GetDBTimeStampStruct()
{
	m_DBTimeStampStruct.year = m_stLocalTime.wYear;
	m_DBTimeStampStruct.month = m_stLocalTime.wMonth;
	m_DBTimeStampStruct.day = m_stLocalTime.wDay;
	m_DBTimeStampStruct.hour = m_stLocalTime.wHour;
	m_DBTimeStampStruct.minute = m_stLocalTime.wMinute;
	m_DBTimeStampStruct.second = m_stLocalTime.wSecond;
	m_DBTimeStampStruct.fraction = static_cast<ULONG>(m_stLocalTime.wMilliseconds*1000000);

	return m_DBTimeStampStruct;
}

//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::GetDbTimeStamp
//*---------------------------------------------------------------
// DESC : Return time info set in the current object as DBTIMESTAMP format
// PARM : N/A
// RETV : DBTIMESTAMP time info
// PRGM : B4nFter
//*---------------------------------------------------------------
DBTIMESTAMP& CTimeSet::GetDbTimeStamp()
{
	m_stDbTimeStamp.year = m_stLocalTime.wYear;
	m_stDbTimeStamp.month = m_stLocalTime.wMonth;
	m_stDbTimeStamp.day = m_stLocalTime.wDay;
	m_stDbTimeStamp.hour = m_stLocalTime.wHour;
	m_stDbTimeStamp.minute = m_stLocalTime.wMinute;
	m_stDbTimeStamp.second = m_stLocalTime.wSecond;
	m_stDbTimeStamp.fraction = static_cast<ULONG>(m_stLocalTime.wMilliseconds*1000000);
	return m_stDbTimeStamp;
}

DBDATE& CTimeSet::GetDBDate()
{
	m_DBDate.year = m_stLocalTime.wYear;
	m_DBDate.month = m_stLocalTime.wMonth;
	m_DBDate.day = m_stLocalTime.wDay;

	return m_DBDate;
}

//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertFileTimeToDbTimeStamp
//*---------------------------------------------------------------
// DESC : Convert specified FILETIME time info to DBTIMESTAMP time info
// PARM : 1 . lpFileTime - Time info
//			2 . lpDbTime - DBTIMESTAMP time info output buffer
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
VOID CTimeSet::ConvertFileTimeToDbTimeStamp(const FILETIME* lpFileTime, DBTIMESTAMP* lpDbTime)
{
	DN_ASSERT(NULL != lpFileTime,	"Invalid!");
	DN_ASSERT(NULL != lpDbTime,		"Invalid!");

	SYSTEMTIME stSystemTime;
	::FileTimeToSystemTime(lpFileTime, &stSystemTime);

	lpDbTime->year     = stSystemTime.wYear;
	lpDbTime->month    = stSystemTime.wMonth;
	lpDbTime->day      = stSystemTime.wDay;
	lpDbTime->hour     = stSystemTime.wHour;
	lpDbTime->minute   = stSystemTime.wMinute;
	lpDbTime->second   = stSystemTime.wSecond;
	lpDbTime->fraction = static_cast<ULONG>(stSystemTime.wMilliseconds * 1000000);

	if (lpDbTime->year < 1900) {
		lpDbTime->year = 1900;
	}
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertDbTimeStampToFileTime
//*---------------------------------------------------------------
// DESC : Convert specified DBTIMESTAMP time info to FILETIME time info
// PARM : 1 . lpDbTime - DBTIMESTAMP time info
//			2 . lpFileTime - FILETIME time info output buffer
// RETV : N/A
// PRGM : B4nFter
//*---------------------------------------------------------------
VOID CTimeSet::ConvertDbTimeStampToFileTime(const DBTIMESTAMP* lpDbTime, FILETIME* lpFileTime)
{
	DN_ASSERT(NULL != lpDbTime,		"Invalid!");
	DN_ASSERT(NULL != lpFileTime,	"Invalid!");

	SYSTEMTIME stSystemTime;
//	::memset(&stSystemTime, 0, sizeof(stSystemTime)); // Setting all members below

	stSystemTime.wDayOfWeek    = 0;
	stSystemTime.wYear         = lpDbTime->year;
	stSystemTime.wMonth        = lpDbTime->month;
	stSystemTime.wDay          = lpDbTime->day;
	stSystemTime.wHour         = lpDbTime->hour;
	stSystemTime.wMinute       = lpDbTime->minute;
	stSystemTime.wSecond       = lpDbTime->second;
	stSystemTime.wMilliseconds = static_cast<WORD>(lpDbTime->fraction / 1000000);

	::SystemTimeToFileTime(&stSystemTime, lpFileTime);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTmToTimeT32_LC
//*---------------------------------------------------------------
// DESC : Convert specified tm time info to __time32_t time info
// PARM : 1 . lpTm - tm time info
// RETV : __time32_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mktime32(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
__time32_t CTimeSet::ConvertTmToTimeT32_LC(tm* lpTm)
{
	DN_ASSERT(NULL != lpTm,	"Invalid!");

	return IrineMktime32(lpTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTmToTimeT64_LC
//*---------------------------------------------------------------
// DESC : Convert specified tm time info to __time64_t time info
// PARM : 1 . lpTm - tm time info
// RETV : __time64_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mktime64(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
__time64_t CTimeSet::ConvertTmToTimeT64_LC(tm* lpTm)
{
	DN_ASSERT(NULL != lpTm,	"Invalid!");

	return IrineMktime64(lpTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTmToTimeT32_GM
//*---------------------------------------------------------------
// DESC : Convert specified tm time info to __time32_t time info
// PARM : 1 . lpTm - tm time info
// RETV : __time32_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mkgmtime32(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
__time32_t CTimeSet::ConvertTmToTimeT32_GM(tm* lpTm)
{
	DN_ASSERT(NULL != lpTm,	"Invalid!");

	return IrineMkgmtime32(lpTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTmToTimeT64_GM
//*---------------------------------------------------------------
// DESC : Convert specified tm time info to __time64_t time info
// PARM : 1 . lpTm - tm time info
// RETV : __time64_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mkgmtime64(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
__time64_t CTimeSet::ConvertTmToTimeT64_GM(tm* lpTm)
{
	DN_ASSERT(NULL != lpTm,	"Invalid!");

	return IrineMkgmtime64(lpTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertDbTimeStampToTimeT32_LC
//*---------------------------------------------------------------
// DESC : Convert specified DBTIMESTAMP time info to __time32_t time info
// PARM : 1 . lpDbTime - DBTIMESTAMP time info
// RETV : __time32_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mktime32(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
__time32_t CTimeSet::ConvertDbTimeStampToTimeT32_LC(const DBTIMESTAMP*lpDbTime)
{
	DN_ASSERT(NULL != lpDbTime,	"Invalid!");

	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	stTm.tm_year	= lpDbTime->year - DF_TM_YEAR_EPOCH;
	stTm.tm_mon		= lpDbTime->month - 1;
	stTm.tm_mday	= lpDbTime->day;
	stTm.tm_hour	= lpDbTime->hour;
	stTm.tm_min		= lpDbTime->minute;
	stTm.tm_sec		= lpDbTime->second;
	stTm.tm_isdst = 0;
	return IrineMktime32(&stTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertDbTimeStampToTimeT64_LC
//*---------------------------------------------------------------
// DESC : Convert specified DBTIMESTAMP time info to __time64_t time info
// PARM : 1 . lpDbTime - DBTIMESTAMP time info
// RETV : __time64_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mktime64(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
__time64_t CTimeSet::ConvertDbTimeStampToTimeT64_LC(const DBTIMESTAMP* lpDbTime)
{
	DN_ASSERT(NULL != lpDbTime,	"Invalid!");

	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	stTm.tm_year	= lpDbTime->year - DF_TM_YEAR_EPOCH;
	stTm.tm_mon		= lpDbTime->month - 1;
	stTm.tm_mday	= lpDbTime->day;
	stTm.tm_hour	= lpDbTime->hour;
	stTm.tm_min		= lpDbTime->minute;
	stTm.tm_sec		= lpDbTime->second;
	stTm.tm_isdst = 0;
	return IrineMktime64(&stTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertDbTimeStampToTimeT32_GM
//*---------------------------------------------------------------
// DESC : Convert specified DBTIMESTAMP time info to __time32_t time info
// PARM : 1 . lpDbTime - DBTIMESTAMP time info
// RETV : __time32_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mkgmtime32(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
__time32_t CTimeSet::ConvertDbTimeStampToTimeT32_GM(const DBTIMESTAMP*lpDbTime)
{
	DN_ASSERT(NULL != lpDbTime,	"Invalid!");

	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	stTm.tm_year	= lpDbTime->year - DF_TM_YEAR_EPOCH;
	stTm.tm_mon		= lpDbTime->month - 1;
	stTm.tm_mday	= lpDbTime->day;
	stTm.tm_hour	= lpDbTime->hour;
	stTm.tm_min		= lpDbTime->minute;
	stTm.tm_sec		= lpDbTime->second;
	stTm.tm_isdst = 0;

	return IrineMkgmtime32(&stTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertDbTimeStampToTimeT64_GM
//*---------------------------------------------------------------
// DESC : Convert specified DBTIMESTAMP time info to __time64_t time info
// PARM : 1 . lpDbTime - DBTIMESTAMP time info
// RETV : __time64_t time info
// PRGM : B4nFter
// P.S.>
//		- Uses _mkgmtime64(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
__time64_t CTimeSet::ConvertDbTimeStampToTimeT64_GM(const DBTIMESTAMP* lpDbTime)
{
	DN_ASSERT(NULL != lpDbTime,	"Invalid!");

	tm stTm;
//	::memset(&stTm, 0, sizeof(stTm)); // No effect (see header comment)

	stTm.tm_year	= lpDbTime->year - DF_TM_YEAR_EPOCH;
	stTm.tm_mon		= lpDbTime->month - 1;
	stTm.tm_mday	= lpDbTime->day;
	stTm.tm_hour	= lpDbTime->hour;
	stTm.tm_min		= lpDbTime->minute;
	stTm.tm_sec		= lpDbTime->second;
	stTm.tm_isdst = 0;

	return IrineMkgmtime64(&stTm);
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTimeT32ToTm_LC
//*---------------------------------------------------------------
// DESC : Convert specified __time32_t time info to tm time info
// PARM : 1 . pTimeT32 - __time32_t time info
//			2 . lpTm - tm time info output buffer
// RETV : TRUE - success / FALSE - failure
// PRGM : B4nFter
// P.S.>
//		- Uses _localtime32_s(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
BOOL CTimeSet::ConvertTimeT32ToTm_LC(__time32_t pTimeT32, tm* lpTm)
{
	DN_ASSERT(NULL != lpTm,	"Invalid!");
	if (pTimeT32 < 0) return FALSE;

	errno_t aRetVal = ::_localtime32_s(lpTm, &pTimeT32);
	if (aRetVal) {
		return FALSE;
	}

	lpTm->tm_year += DF_TM_YEAR_EPOCH;
	lpTm->tm_mon += 1;

	return TRUE;
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTimeT64ToTm_LC
//*---------------------------------------------------------------
// DESC : Convert specified __time64_t time info to tm time info
// PARM : 1 . pTimeT64 - __time64_t time info
//			2 . lpTm - tm time info output buffer
// RETV : TRUE - success / FALSE - failure
// PRGM : B4nFter
// P.S.>
//		- Uses _localtime64_s(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
BOOL CTimeSet::ConvertTimeT64ToTm_LC(__time64_t pTimeT64, tm* lpTm)
{
	DN_ASSERT(NULL != lpTm,	"Invalid!");
	if (pTimeT64 < 0 || pTimeT64 > DF_TIME64_MAX) return FALSE;

	errno_t aRetVal = ::_localtime64_s(lpTm, &pTimeT64);
	if (aRetVal) {
		return FALSE;
	}

	lpTm->tm_year += DF_TM_YEAR_EPOCH;
	lpTm->tm_mon += 1;

	return TRUE;
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTimeT32ToTm_GM
//*---------------------------------------------------------------
// DESC : Convert specified __time32_t time info to tm time info
// PARM : 1 . pTimeT32 - __time32_t time info
//			2 . lpTm - tm time info output buffer
// RETV : TRUE - success / FALSE - failure
// PRGM : B4nFter
// P.S.>
//		- Uses _gmtime32_s(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
BOOL CTimeSet::ConvertTimeT32ToTm_GM(__time32_t pTimeT32, tm* lpTm)
{
	DN_ASSERT(NULL != lpTm,	"Invalid!");
	if (pTimeT32 < 0) return FALSE;

	errno_t aRetVal = ::_gmtime32_s(lpTm, &pTimeT32);
	if (aRetVal) {
		return FALSE;
	}

	lpTm->tm_year += DF_TM_YEAR_EPOCH;
	lpTm->tm_mon += 1;

	return TRUE;
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTimeT64ToTm_GM
//*---------------------------------------------------------------
// DESC : Convert specified __time64_t time info to tm time info
// PARM : 1 . pTimeT64 - __time64_t time info
//			2 . lpTm - tm time info output buffer
// RETV : TRUE - success / FALSE - failure
// PRGM : B4nFter
// P.S.>
//		- Uses _gmtime32_s(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
BOOL CTimeSet::ConvertTimeT64ToTm_GM(__time64_t pTimeT64, tm* lpTm)
{
	DN_ASSERT(NULL != lpTm,	"Invalid!");
	if (pTimeT64 < 0 || pTimeT64 > DF_TIME64_MAX) return FALSE;

	errno_t aRetVal = ::_gmtime64_s(lpTm, &pTimeT64);
	if (aRetVal) {
		return FALSE;
	}

	lpTm->tm_year += DF_TM_YEAR_EPOCH;
	lpTm->tm_mon += 1;

	return TRUE;
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTimeT32ToDbTimeStamp_LC
//*---------------------------------------------------------------
// DESC : Convert specified __time32_t time info to DBTIMESTAMP time info
// PARM : 1 . pTimeT32 - __time32_t time info
//			2 . lpDbTime - DBTIMESTAMP time info output buffer
// RETV : TRUE - success / FALSE - failure
// PRGM : B4nFter
// P.S.>
//		- Uses _localtime32_s(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
BOOL CTimeSet::ConvertTimeT32ToDbTimeStamp_LC(__time32_t pTimeT32, DBTIMESTAMP* lpDbTime)
{
	DN_ASSERT(NULL != lpDbTime,	"Invalid!");
	if (pTimeT32 < 0) return FALSE;

	tm stTm;
	errno_t aRetVal = ::_localtime32_s(&stTm, &pTimeT32);
	if (aRetVal) {
		return FALSE;
	}

	lpDbTime->year		= static_cast<SHORT>(stTm.tm_year + DF_TM_YEAR_EPOCH);
	lpDbTime->month		= static_cast<USHORT>(stTm.tm_mon + 1);
	lpDbTime->day		= static_cast<USHORT>(stTm.tm_mday);
	lpDbTime->hour		= static_cast<USHORT>(stTm.tm_hour);
	lpDbTime->minute	= static_cast<USHORT>(stTm.tm_min);
	lpDbTime->second	= static_cast<USHORT>(stTm.tm_sec);
	lpDbTime->fraction	= 0;

	return TRUE;
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTimeT64ToDbTimeStamp_LC
//*---------------------------------------------------------------
// DESC : Convert specified __time64_t time info to DBTIMESTAMP time info
// PARM : 1 . pTimeT64 - __time64_t time info
//			2 . lpDbTime - DBTIMESTAMP time info output buffer
// RETV : TRUE - success / FALSE - failure
// PRGM : B4nFter
// P.S.>
//		- Uses _localtime64_s(), converting based on current system calendar time
//		- Calendar time (Calendar Value) is affected by environment variable TZ (ex> Korea TZ = GMT - 09:00:00)
//*---------------------------------------------------------------
BOOL CTimeSet::ConvertTimeT64ToDbTimeStamp_LC(__time64_t pTimeT64, DBTIMESTAMP* lpDbTime)
{
	DN_ASSERT(NULL != lpDbTime,	"Invalid!");
	if (pTimeT64 < 0 || pTimeT64 > DF_TIME64_MAX) return FALSE;

	tm stTm;
	errno_t aRetVal = ::_localtime64_s(&stTm, &pTimeT64);
	if (aRetVal) {
		return FALSE;
	}

	lpDbTime->year		= static_cast<SHORT>(stTm.tm_year + DF_TM_YEAR_EPOCH);
	lpDbTime->month		= static_cast<USHORT>(stTm.tm_mon + 1);
	lpDbTime->day		= static_cast<USHORT>(stTm.tm_mday);
	lpDbTime->hour		= static_cast<USHORT>(stTm.tm_hour);
	lpDbTime->minute	= static_cast<USHORT>(stTm.tm_min);
	lpDbTime->second	= static_cast<USHORT>(stTm.tm_sec);
	lpDbTime->fraction	= 0;

	return TRUE;
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTimeT32ToDbTimeStamp_GM
//*---------------------------------------------------------------
// DESC : Convert specified __time32_t time info to DBTIMESTAMP time info
// PARM : 1 . pTimeT32 - __time32_t time info
//			2 . lpDbTime - DBTIMESTAMP time info output buffer
// RETV : TRUE - success / FALSE - failure
// PRGM : B4nFter
// P.S.>
//		- Uses _gmtime32_s(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
BOOL CTimeSet::ConvertTimeT32ToDbTimeStamp_GM(__time32_t pTimeT32, DBTIMESTAMP* lpDbTime)
{
	DN_ASSERT(NULL != lpDbTime,	"Invalid!");
	if (pTimeT32 < 0) return FALSE;

	tm stTm;
	errno_t aRetVal = ::_gmtime32_s(&stTm, &pTimeT32);
	if (aRetVal) {
		return FALSE;
	}

	lpDbTime->year		= static_cast<SHORT>(stTm.tm_year + DF_TM_YEAR_EPOCH);
	lpDbTime->month		= static_cast<USHORT>(stTm.tm_mon + 1);
	lpDbTime->day		= static_cast<USHORT>(stTm.tm_mday);
	lpDbTime->hour		= static_cast<USHORT>(stTm.tm_hour);
	lpDbTime->minute	= static_cast<USHORT>(stTm.tm_min);
	lpDbTime->second	= static_cast<USHORT>(stTm.tm_sec);
	lpDbTime->fraction	= 0;

	return TRUE;
}


//*---------------------------------------------------------------
// TYPE : FUNCTION
// NAME : CTimeSet::ConvertTimeT64ToDbTimeStamp_GM
//*---------------------------------------------------------------
// DESC : Convert specified __time64_t time info to DBTIMESTAMP time info
// PARM : 1 . pTimeT64 - __time64_t time info
//			2 . lpDbTime - DBTIMESTAMP time info output buffer
// RETV : TRUE - success / FALSE - failure
// PRGM : B4nFter
// P.S.>
//		- Uses _gmtime32_s(), converting based on GMT
//		- GMT (Greenwich Mean Time) is world standard time based on Greenwich Observatory (used virtually identically to UTC, Coordinated Universal Time, in C runtime time functions)
//*---------------------------------------------------------------
BOOL CTimeSet::ConvertTimeT64ToDbTimeStamp_GM(__time64_t pTimeT64, DBTIMESTAMP* lpDbTime)
{
	DN_ASSERT(NULL != lpDbTime,	"Invalid!");
	if (pTimeT64 < 0 || pTimeT64 > DF_TIME64_MAX) return FALSE;

	tm stTm;
	errno_t aRetVal = ::_gmtime64_s(&stTm, &pTimeT64);
	if (aRetVal) {
		return FALSE;
	}

	lpDbTime->year		= static_cast<SHORT>(stTm.tm_year + DF_TM_YEAR_EPOCH);
	lpDbTime->month		= static_cast<USHORT>(stTm.tm_mon + 1);
	lpDbTime->day		= static_cast<USHORT>(stTm.tm_mday);
	lpDbTime->hour		= static_cast<USHORT>(stTm.tm_hour);
	lpDbTime->minute	= static_cast<USHORT>(stTm.tm_min);
	lpDbTime->second	= static_cast<USHORT>(stTm.tm_sec);
	lpDbTime->fraction	= 0;

	return TRUE;
}


CTimeSet::EF_DAYOFWEEK CTimeSet::CalculateDayOfWeek()		// 20100728
{
	return(CTimeSet::CalculateDayOfWeek(m_stLocalTime.wYear, m_stLocalTime.wMonth, m_stLocalTime.wDay));
}


CTimeSet::EF_DAYOFWEEK CTimeSet::CalculateDayOfWeek(WORD wYear, WORD wMonth, WORD wDay)		// 20100728
{
	INT aMonthDays[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };	// 12 Month

	long aTotal = (wYear-1)*365L + (wYear-1)/4 - (wYear-1)/100 + (wYear-1)/400;

	if (!(wYear%4) && (wYear%100) || !(wYear%400)) {
		++aMonthDays[1];
	}

	for (int aIndex = 0 ; wMonth-1 > aIndex ; ++aIndex) {
		aTotal += aMonthDays[aIndex];
	}

	aTotal += wDay;

	return(static_cast<CTimeSet::EF_DAYOFWEEK>(aTotal % 7));
}
