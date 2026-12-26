// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// PageRender.h : interface of the CPageRender class
//

#pragma once

#include <fpdfview.h>
#include <fpdf_progressive.h>
#include <cpp/fpdf_scopers.h>

class CRibbonPDFDoc;


// Night mode colors: what white paper and black ink turn into
const COLORREF kNightPaper = RGB(38, 38, 38);
const COLORREF kNightInk = RGB(216, 216, 216);


// Renders a part of a page into a DIB section in short time slices, so that the program
// keeps responding while a heavy page (scans, maps, drawings) is being drawn.
// While a render is in progress the page must not be rendered in any other way:
// PDFium keeps the progress in the page object. The document tracks active renders
// for that reason (CRibbonPDFDoc::IsPageRendering, CancelRenders).

class CPageRender
{
public:
	CPageRender();
	~CPageRender();
	CPageRender(const CPageRender&) = delete;
	CPageRender& operator=(const CPageRender&) = delete;

	// Prepares rendering of rcArea (relative to the page's top left corner) of a page laid
	// out at sizePage. Fails if the page is being rendered elsewhere or cannot be loaded.
	BOOL Start(CRibbonPDFDoc* pDoc, int nPage, CSize sizePage, int nRotation, const CRect& rcArea,
		int nFlags, BOOL bNightMode);
	// Renders for about nBudgetMs; returns TRUE when the render has finished
	// (DetachBitmap() then returns the result, or nullptr if rendering failed)
	BOOL Continue(int nBudgetMs);
	// Stops an unfinished render and frees everything
	void Abort();
	HBITMAP DetachBitmap();

	BOOL IsActive() const { return m_pDoc != nullptr; }
	int GetPage() const { return m_nPage; }
	CSize GetPageSize() const { return m_sizePage; }
	int GetRotation() const { return m_nRotation; }
	const CRect& GetArea() const { return m_rcArea; }

	// Turns the colors of a rendered BGRx bitmap into night mode colors
	static void ApplyNightMode(void* pBits, int cx, int cy);

private:
	struct Pause : IFSDK_PAUSE
	{
		LONGLONG llDeadline;
	};
	static FPDF_BOOL NeedToPauseNow(IFSDK_PAUSE* pThis);
	void Finish(BOOL bSucceeded);

	CRibbonPDFDoc* m_pDoc;      // set while a render is active
	int m_nPage;
	CSize m_sizePage;
	int m_nRotation;
	CRect m_rcArea;
	int m_nFlags;
	BOOL m_bNightMode;
	FPDF_PAGE m_page;
	BOOL m_bStarted;            // PDFium holds render state in the page
	HBITMAP m_hBitmap;
	void* m_pBits;
	ScopedFPDFBitmap m_bitmap;
	HBITMAP m_hResult;          // finished bitmap waiting for DetachBitmap()
};
