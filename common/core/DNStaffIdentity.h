// =============================================================================
// IrineCore — common/core/DNStaffIdentity.h
// Unified GM / Developer title resolution and fallback name prefix helpers.
//
// Policy:
//   - Characters belonging to GM accounts (AccountLevel 10..99) or Developer
//     accounts (AccountLevel 100) are automatically granted and equipped with
//     the matching appellation title if one exists in appellationtable.dnt.
//   - If no matching title exists for that staff role (e.g. Developer on stock
//     Cap 60 GameRes, which ships [GM] AppID 1162 but no [Dev] title), the
//     server prepends "[GM] " or "[Dev] " to the character's in-game display
//     name (clamped safely to NAMELENMAX - 1 = 16 WCHARs) while preserving the
//     raw database character name for persistence and whispers/invites.
// =============================================================================
#pragma once

#include <cstddef>
#include <cwchar>

namespace Irine {
namespace StaffIdentity {

// Matches eAccountLevel in common/protocol/DNCommonDef.h
static constexpr int kAccountLevelNew       = 10;
static constexpr int kAccountLevelQA        = 99;
static constexpr int kAccountLevelDeveloper = 100;
static constexpr size_t kMaxDisplayNameChars = 16; // NAMELENMAX (17) - 1 NUL

enum class StaffRole : int
{
    None      = 0,
    GM        = 1,
    Developer = 2,
};

inline StaffRole ClassifyAccountLevel(int accountLevel) noexcept
{
    if (accountLevel == kAccountLevelDeveloper)
        return StaffRole::Developer;
    if (accountLevel >= kAccountLevelNew && accountLevel <= kAccountLevelQA)
        return StaffRole::GM;
    return StaffRole::None;
}

inline wchar_t ToLowerAsciiW(wchar_t ch) noexcept
{
    if (ch >= L'A' && ch <= L'Z')
        return static_cast<wchar_t>(ch + (L'a' - L'A'));
    return ch;
}

inline bool StartsWithCaseInsensitiveW(const wchar_t* text, const wchar_t* prefix) noexcept
{
    if (!text || !prefix)
        return false;
    while (*prefix)
    {
        if (*text == L'\0')
            return false;
        if (ToLowerAsciiW(*text) != ToLowerAsciiW(*prefix))
            return false;
        ++text;
        ++prefix;
    }
    return true;
}

inline bool ContainsCaseInsensitiveW(const wchar_t* haystack, const wchar_t* needle) noexcept
{
    if (!haystack || !needle || *needle == L'\0')
        return false;
    for (const wchar_t* p = haystack; *p != L'\0'; ++p)
    {
        if (StartsWithCaseInsensitiveW(p, needle))
            return true;
    }
    return false;
}

inline bool EqualsCaseInsensitiveW(const wchar_t* a, const wchar_t* b) noexcept
{
    if (!a || !b)
        return false;
    while (*a && *b)
    {
        if (ToLowerAsciiW(*a) != ToLowerAsciiW(*b))
            return false;
        ++a;
        ++b;
    }
    return (*a == L'\0' && *b == L'\0');
}

inline const wchar_t* GetPrefixForRole(StaffRole role) noexcept
{
    switch (role)
    {
    case StaffRole::Developer: return L"[Dev] ";
    case StaffRole::GM:        return L"[GM] ";
    default:                   return L"";
    }
}

inline bool HasStaffNamePrefix(const wchar_t* name) noexcept
{
    if (!name || *name == L'\0')
        return false;
    return StartsWithCaseInsensitiveW(name, L"[GM]") ||
           StartsWithCaseInsensitiveW(name, L"[Dev]");
}

// Strips a leading "[GM] ", "[GM]", "[Dev] ", or "[Dev]" tag (case-insensitive)
// so whispers, invites, and lookups against DB character names always succeed.
inline const wchar_t* StripStaffNamePrefix(const wchar_t* name) noexcept
{
    if (!name)
        return nullptr;
    if (StartsWithCaseInsensitiveW(name, L"[Dev] "))
        return name + 6;
    if (StartsWithCaseInsensitiveW(name, L"[Dev]"))
        return name + 5;
    if (StartsWithCaseInsensitiveW(name, L"[GM] "))
        return name + 5;
    if (StartsWithCaseInsensitiveW(name, L"[GM]"))
        return name + 4;
    return name;
}

// Formats an in-game character display name into outBuf (guaranteed NUL-terminated,
// clamped to min(outBufCount - 1, kMaxDisplayNameChars)).
inline void FormatStaffDisplayName(
    const wchar_t* rawName,
    int accountLevel,
    bool hasStaffTitle,
    wchar_t* outBuf,
    size_t outBufCount) noexcept
{
    if (!outBuf || outBufCount == 0)
        return;

    outBuf[0] = L'\0';
    if (!rawName || *rawName == L'\0')
        return;

    size_t maxChars = outBufCount - 1;
    if (maxChars > kMaxDisplayNameChars)
        maxChars = kMaxDisplayNameChars;

    const StaffRole role = ClassifyAccountLevel(accountLevel);
    const wchar_t* prefix = (!hasStaffTitle && role != StaffRole::None && !HasStaffNamePrefix(rawName))
        ? GetPrefixForRole(role)
        : L"";

    size_t pos = 0;
    while (prefix[pos] != L'\0' && pos < maxChars)
    {
        outBuf[pos] = prefix[pos];
        ++pos;
    }

    size_t srcIdx = 0;
    while (rawName[srcIdx] != L'\0' && pos < maxChars)
    {
        outBuf[pos] = rawName[srcIdx];
        ++pos;
        ++srcIdx;
    }
    outBuf[pos] = L'\0';
}

// Matches localized appellation titles in appellationtable.dnt + uistring.xml
inline bool IsGMTitleName(const wchar_t* titleText) noexcept
{
    if (!titleText || *titleText == L'\0')
        return false;
    return EqualsCaseInsensitiveW(titleText, L"[GM]") ||
           EqualsCaseInsensitiveW(titleText, L"GM");
}

inline bool IsDevTitleName(const wchar_t* titleText) noexcept
{
    if (!titleText || *titleText == L'\0')
        return false;
    return EqualsCaseInsensitiveW(titleText, L"[Dev]") ||
           EqualsCaseInsensitiveW(titleText, L"Dev") ||
           EqualsCaseInsensitiveW(titleText, L"[Developer]") ||
           EqualsCaseInsensitiveW(titleText, L"Developer");
}

} // namespace StaffIdentity
} // namespace Irine
