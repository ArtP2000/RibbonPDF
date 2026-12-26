// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// RibbonPDF.h : main header file for the RibbonPDF application
//
#pragma once

#ifndef __AFXWIN_H__
	#error "include 'pch.h' before including this file for PCH"
#endif

#include "resource.h"       // main symbols
#include "PrintLayout.h"

// Page cache sizes offered in the View tab, in megabytes (the order of the ribbon list)
const int kPageCacheSizesMB[] = { 16, 32, 64, 128, 256 };
const int kDefaultPageCacheMB = 64;


// CRibbonPDFApp:
// See RibbonPDF.cpp for the implementation of this class
//

class CRibbonPDFApp : public CWinAppEx
{
public:
	CRibbonPDFApp() noexcept;

// Settings (stored in the registry)
	enum PageLayout { kContinuous = 0, kSinglePage = 1, kTwoPages = 2 };
	// The order of the ribbon list
	enum Language { kLanguageAuto = 0, kLanguageEnglish = 1, kLanguageRussian = 2 };

	BOOL m_bSmoothScrolling;
	BOOL m_bSmoothZoom;
	BOOL m_bNightMode;
	BOOL m_bFastRendering;  // no anti-aliasing: for slow computers
	int m_nPageCacheMB;     // one of kPageCacheSizesMB
	int m_nPageLayout;      // PageLayout
	CPrintOptions m_printOptions;
	int m_nLanguage;        // Language; takes effect after a restart
	int m_nTextFont;        // the last style used for added text
	float m_fTextSize;
	COLORREF m_clrText;

	void SetPageCacheSize(int nMegabytes);
	void SetNightMode(BOOL bNightMode);
	void SetFastRendering(BOOL bFastRendering);
	void SetPageLayout(int nLayout);
	void SetLanguage(int nLanguage);
	void SetTextStyle(int nFont, float fSize, COLORREF color);
	void SetPrintOptions(const CPrintOptions& options);

	// The Windows print dialog (PrintDlgEx) with the program's printer settings, like
	// CWinApp::DoPrintDialog() does for the older dialog
	HRESULT DoPrintDialogEx(PRINTDLGEX* pPD);

// Overrides
public:
	virtual BOOL InitInstance();
	virtual int ExitInstance();

// Implementation
	virtual void PreLoadState();
	virtual HINSTANCE LoadAppLangResourceDLL();

protected:
	afx_msg void OnAppAbout();
	afx_msg void OnViewSmoothScrolling();
	afx_msg void OnUpdateViewSmoothScrolling(CCmdUI* pCmdUI);
	afx_msg void OnViewSmoothZoom();
	afx_msg void OnUpdateViewSmoothZoom(CCmdUI* pCmdUI);
	afx_msg void OnFilePrintFit();
	afx_msg void OnUpdateFilePrintFit(CCmdUI* pCmdUI);
	afx_msg void OnFilePrintActual();
	afx_msg void OnUpdateFilePrintActual(CCmdUI* pCmdUI);
	DECLARE_MESSAGE_MAP()
};

extern CRibbonPDFApp theApp;
