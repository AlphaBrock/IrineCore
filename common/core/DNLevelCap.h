// =============================================================================
// IrineCore — common/core/DNLevelCap.h
// Centralized compile-time level cap & cap-version gameplay feature safeguards.
//
// Configure via CMake:
//   cmake -S . -B build -DIRINE_LEVEL_CAP=60   (default: Cap 60 -> defines CAP_60)
//   cmake -S . -B build -DIRINE_LEVEL_CAP=70   (future:  Cap 70 -> defines CAP_70)
//
// Usage:
//   #if defined(CAP_60)                    // Code specific to Cap 60
//   #if IRINE_CAP_AT_LEAST(70)             // Cap 70 and above (Talismans, Dragon Jades)
//   #if IRINE_CAP_MAX(60)                  // Up to Cap 60 (Potentials, Suffixes)
//   #if IRINE_FEATURE_TALISMAN_GAMEPLAY    // Cap-gated gameplay logic (preserves wire ABI)
// =============================================================================
#pragma once

#ifndef IRINE_LEVEL_CAP
#define IRINE_LEVEL_CAP 60
#endif

// Exact cap markers (also injected by CMake as -DCAP_<N>=1)
#if IRINE_LEVEL_CAP == 40 && !defined(CAP_40)
#define CAP_40 1
#elif IRINE_LEVEL_CAP == 50 && !defined(CAP_50)
#define CAP_50 1
#elif IRINE_LEVEL_CAP == 60 && !defined(CAP_60)
#define CAP_60 1
#elif IRINE_LEVEL_CAP == 70 && !defined(CAP_70)
#define CAP_70 1
#elif IRINE_LEVEL_CAP == 80 && !defined(CAP_80)
#define CAP_80 1
#elif IRINE_LEVEL_CAP == 90 && !defined(CAP_90)
#define CAP_90 1
#endif

// Range comparison helpers for progressive multi-cap isolation on a single branch
#define IRINE_CAP_EQ(cap)       (IRINE_LEVEL_CAP == (cap))
#define IRINE_CAP_AT_LEAST(cap) (IRINE_LEVEL_CAP >= (cap))
#define IRINE_CAP_MAX(cap)      (IRINE_LEVEL_CAP <= (cap))

// -----------------------------------------------------------------------------
// Cap-Gated Gameplay Feature Flags
// Note: Wire-protocol struct/packet #defines (such as PRE_ADD_TALISMAN_SYSTEM)
// remain governed by DNDefine_Patch.h to preserve binary ABI compatibility with
// DragonNest.exe; use the IRINE_FEATURE_* flags below to isolate gameplay rules.
// -----------------------------------------------------------------------------

// Wellsprings / Source items (ITEMTYPE_SOURCE = 90) — introduced in Cap 40/50/60
#ifndef IRINE_FEATURE_WELLSPRING
#define IRINE_FEATURE_WELLSPRING IRINE_CAP_AT_LEAST(40)
#endif

// Dragon Expedition / Fellowship Crests (GLYPH_DRAGON1..4) — Cap 60+
#ifndef IRINE_FEATURE_DRAGON_FELLOWSHIP_GLYPH
#define IRINE_FEATURE_DRAGON_FELLOWSHIP_GLYPH IRINE_CAP_AT_LEAST(60)
#endif

// Potential & Suffix gear crafting/enchanting — Cap 40..60 (replaced by Dragon Jades in Cap 70+)
#ifndef IRINE_FEATURE_PREFIX_POTENTIAL
#define IRINE_FEATURE_PREFIX_POTENTIAL IRINE_CAP_MAX(60)
#endif

// Talisman gameplay progression — Cap 70+ only (disabled on CAP_60)
#ifndef IRINE_FEATURE_TALISMAN_GAMEPLAY
#if defined(CAP_60) || IRINE_CAP_MAX(60)
#define IRINE_FEATURE_TALISMAN_GAMEPLAY 0
#else
#define IRINE_FEATURE_TALISMAN_GAMEPLAY 1
#endif
#endif

// Dragon Jade gameplay progression — Cap 70+ only (disabled on CAP_60)
#ifndef IRINE_FEATURE_DRAGON_JADE_GAMEPLAY
#if defined(CAP_60) || IRINE_CAP_MAX(60)
#define IRINE_FEATURE_DRAGON_JADE_GAMEPLAY 0
#else
#define IRINE_FEATURE_DRAGON_JADE_GAMEPLAY 1
#endif
#endif
