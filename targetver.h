// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

#pragma once

// The program's own code must run on Windows XP: declaring XP as the target makes
// the SDK hide newer APIs, so any accidental use of them fails to compile.
// Features of newer systems must be loaded dynamically (GetProcAddress).

#include <WinSDKVer.h>

#define WINVER			0x0501	// Windows XP
#define _WIN32_WINNT	0x0501
#define _WIN32_IE		0x0600

#include <SDKDDKVer.h>
