// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// PageRender.cpp : implementation of the CPageRender class
//

#include "pch.h"
#include "framework.h"
#include "RibbonPDFDoc.h"
#include "PageRender.h"

#include <fpdf_formfill.h>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

namespace
{
	LONGLONG GetPerformanceCounter()
	{
		LARGE_INTEGER li;
		::QueryPerformanceCounter(&li);
		return li.QuadPart;
	}

	LONGLONG MillisecondsToCounts(int nMilliseconds)
	{
		LARGE_INTEGER liFrequency;
		::QueryPerformanceFrequency(&liFrequency);
		return liFrequency.QuadPart * nMilliseconds / 1000;
	}
}

CPageRender::CPageRender()
	: m_pDoc(nullptr)
	, m_nPage(-1)
	, m_sizePage(0, 0)
	, m_nRotation(0)
	, m_nFlags(0)
	, m_bNightMode(FALSE)
	, m_page(nullptr)
	, m_bStarted(FALSE)
	, m_hBitmap(nullptr)
	, m_pBits(nullptr)
	, m_hResult(nullptr)
{
}

CPageRender::~CPageRender()
{
	Abort();
	if (m_hResult != nullptr)
		::DeleteObject(m_hResult);
}

BOOL CPageRender::Start(CRibbonPDFDoc* pDoc, int nPage, CSize sizePage, int nRotation, const CRect& rcArea,
	int nFlags, BOOL bNightMode)
{
	Abort();
	if (m_hResult != nullptr)
	{
		::DeleteObject(m_hResult);
		m_hResult = nullptr;
	}

	if (pDoc->IsPageRendering(nPage) || rcArea.IsRectEmpty())
		return FALSE;
	FPDF_PAGE page = pDoc->GetPage(nPage);
	if (page == nullptr)
		return FALSE;

	// PDFium renders straight into the DIB section, which GDI later copies from
	const int cx = rcArea.Width();
	const int cy = rcArea.Height();
	BITMAPINFO bmi = {};
	bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	bmi.bmiHeader.biWidth = cx;
	bmi.bmiHeader.biHeight = -cy;   // top-down, like PDFium bitmaps
	bmi.bmiHeader.biPlanes = 1;
	bmi.bmiHeader.biBitCount = 32;
	bmi.bmiHeader.biCompression = BI_RGB;
	m_hBitmap = ::CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &m_pBits, nullptr, 0);
	if (m_hBitmap == nullptr)
		return FALSE;
	m_bitmap.reset(FPDFBitmap_CreateEx(cx, cy, FPDFBitmap_BGRx, m_pBits, cx * 4));
	if (!m_bitmap)
	{
		::DeleteObject(m_hBitmap);
		m_hBitmap = nullptr;
		return FALSE;
	}
	FPDFBitmap_FillRect(m_bitmap.get(), 0, 0, cx, cy, 0xFFFFFFFF);

	m_pDoc = pDoc;
	m_nPage = nPage;
	m_sizePage = sizePage;
	m_nRotation = nRotation;
	m_rcArea = rcArea;
	m_nFlags = nFlags;
	m_bNightMode = bNightMode;
	m_page = page;
	m_bStarted = FALSE;
	pDoc->RegisterRender(this);
	return TRUE;
}

FPDF_BOOL CPageRender::NeedToPauseNow(IFSDK_PAUSE* pThis)
{
	return GetPerformanceCounter() >= static_cast<Pause*>(pThis)->llDeadline;
}

BOOL CPageRender::Continue(int nBudgetMs)
{
	if (!IsActive())
		return TRUE;

	Pause pause;
	pause.version = 1;
	pause.NeedToPauseNow = &CPageRender::NeedToPauseNow;
	pause.user = nullptr;
	pause.llDeadline = GetPerformanceCounter() + MillisecondsToCounts(nBudgetMs);

	int nStatus;
	if (!m_bStarted)
	{
		m_bStarted = TRUE;
		nStatus = FPDF_RenderPageBitmap_Start(m_bitmap.get(), m_page, -m_rcArea.left, -m_rcArea.top,
			m_sizePage.cx, m_sizePage.cy, m_nRotation, m_nFlags, &pause);
	}
	else
	{
		nStatus = FPDF_RenderPage_Continue(m_page, &pause);
	}

	if (nStatus == FPDF_RENDER_TOBECONTINUED)
		return FALSE;

	Finish(nStatus == FPDF_RENDER_DONE);
	return TRUE;
}

void CPageRender::Finish(BOOL bSucceeded)
{
	FPDF_RenderPage_Close(m_page);
	m_bStarted = FALSE;

	if (bSucceeded)
	{
		// Form fields are drawn separately and quickly; they are not part of the page content
		if (m_pDoc->GetFormHandle() != nullptr)
		{
			FPDF_FFLDraw(m_pDoc->GetFormHandle(), m_bitmap.get(), m_page, -m_rcArea.left, -m_rcArea.top,
				m_sizePage.cx, m_sizePage.cy, m_nRotation, m_nFlags);
		}
		if (m_bNightMode)
			ApplyNightMode(m_pBits, m_rcArea.Width(), m_rcArea.Height());
		m_hResult = m_hBitmap;
	}
	else
	{
		::DeleteObject(m_hBitmap);
	}

	m_bitmap.reset();
	m_hBitmap = nullptr;
	m_pBits = nullptr;
	m_page = nullptr;
	CRibbonPDFDoc* pDoc = m_pDoc;
	m_pDoc = nullptr;
	pDoc->UnregisterRender(this);
}

void CPageRender::Abort()
{
	if (!IsActive())
		return;

	if (m_bStarted)
		FPDF_RenderPage_Close(m_page);
	m_bStarted = FALSE;
	m_bitmap.reset();
	::DeleteObject(m_hBitmap);
	m_hBitmap = nullptr;
	m_pBits = nullptr;
	m_page = nullptr;
	CRibbonPDFDoc* pDoc = m_pDoc;
	m_pDoc = nullptr;
	pDoc->UnregisterRender(this);
}

HBITMAP CPageRender::DetachBitmap()
{
	HBITMAP hBitmap = m_hResult;
	m_hResult = nullptr;
	return hBitmap;
}

void CPageRender::ApplyNightMode(void* pBits, int cx, int cy)
{
	// Linear map of every channel: white becomes kNightPaper, black becomes kNightInk
	BYTE table[3][256];
	const int paper[3] = { GetBValue(kNightPaper), GetGValue(kNightPaper), GetRValue(kNightPaper) };
	const int ink[3] = { GetBValue(kNightInk), GetGValue(kNightInk), GetRValue(kNightInk) };
	for (int c = 0; c < 3; c++)
		for (int v = 0; v < 256; v++)
			table[c][v] = static_cast<BYTE>(ink[c] - (ink[c] - paper[c]) * v / 255);

	BYTE* p = static_cast<BYTE*>(pBits);
	BYTE* const pEnd = p + static_cast<size_t>(cx) * cy * 4;
	for (; p < pEnd; p += 4)
	{
		p[0] = table[0][p[0]];
		p[1] = table[1][p[1]];
		p[2] = table[2][p[2]];
	}
}
