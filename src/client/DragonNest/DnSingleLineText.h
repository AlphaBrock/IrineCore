#pragma once
#include <string>

// UI strings use a literal "\n" for line breaks and "#x" color tags. Only CEtUITextBox::AddColorText
// understands them, so one-line controls (statics, combo boxes) must be given text passed through here.
// Line breaks and blanks collapse to one space, both ends are trimmed and color tags are removed.
inline std::wstring MakeSingleLineText( const std::wstring& strText )
{
	// Tags handled by CEtUITextBox::AddColorText.
	static const std::wstring s_strColorTags = L"rgbyevsjwhd";

	std::wstring strResult;
	strResult.reserve( strText.size() );

	const size_t nLength = strText.size();
	bool bPendingSpace = false;

	for( size_t i = 0; i < nLength; ++i )
	{
		const wchar_t ch = strText[i];
		const wchar_t chNext = ( i + 1 < nLength ) ? strText[i + 1] : L'\0';

		if( ch == L'\\' && chNext == L'n' )
		{
			bPendingSpace = true;
			++i;
			continue;
		}

		if( ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n' )
		{
			bPendingSpace = true;
			continue;
		}

		if( ch == L'#' )
		{
			if( chNext != L'\0' && s_strColorTags.find( chNext ) != std::wstring::npos )
			{
				++i;
				continue;
			}

			// A tag cut off by the end of the line has no letter to skip.
			const bool bLiteralBreak = ( chNext == L'\\' && i + 2 < nLength && strText[i + 2] == L'n' );
			if( chNext == L'\0' || chNext == L'\r' || chNext == L'\n' || bLiteralBreak )
				continue;
		}

		if( bPendingSpace && !strResult.empty() )
			strResult += L' ';
		bPendingSpace = false;

		strResult += ch;
	}

	return strResult;
}
