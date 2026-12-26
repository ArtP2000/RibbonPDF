// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// RibbonPDFView.cpp : implementation of the CRibbonPDFView class: layout, drawing,
// scrolling, zooming and printing. Text, links and comments are in RibbonPDFViewText.cpp.
//

#include "pch.h"
#include "framework.h"
#include "RibbonPDF.h"

#include "RibbonPDFDoc.h"
#include "RibbonPDFView.h"
#include "MainFrm.h"

#include <fpdf_doc.h>

#include <algorithm>
#include <cmath>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

namespace
{
	const int kMargin = 16;         // space around the pages, in pixels
	const int kPageGap = 16;        // space between pages, in pixels
	const int kFarAway = 1 << 28;   // where pages that are not shown are placed, in pixels
	const int kLineStep = 40;       // scroll step for arrow keys and scroll bar arrows
	const double kMinZoom = 0.1;
	const double kMaxZoom = 8.0;
	const double kZoomLevels[] = { 0.1, 0.25, 0.33, 0.5, 0.67, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 4.0, 6.0, 8.0 };
	const double kWheelZoomFactor = 1.2;    // per wheel notch with Ctrl
	// PDFium flags for drawing pages on the screen
	int GetScreenRenderFlags()
	{
		if (theApp.m_bFastRendering)
			return FPDF_ANNOT | FPDF_RENDER_NO_SMOOTHTEXT | FPDF_RENDER_NO_SMOOTHIMAGE | FPDF_RENDER_NO_SMOOTHPATH;
		// In night mode the colored edges of LCD text would show after the colors are inverted
		return theApp.m_bNightMode ? FPDF_ANNOT : FPDF_ANNOT | FPDF_LCD_TEXT;
	}

	// Appearance
	const COLORREF kBackground = RGB(214, 219, 227);
	const COLORREF kNightBackground = RGB(64, 67, 72);
	const int kShadowSize = 6;
	const CSize kShadowOffset(1, 2);
	const double kShadowStrength = 0.35;

	// Printing
	const int kPreviewMaxSide = 1600;   // bitmap size limit for print preview
	const int kMaxPrintDpi = 300;       // resolution of pages printed as bitmaps
	const int kPrintBandHeight = 512;   // pages printed as bitmaps are rendered in bands
	const int kMaxPageRanges = 64;      // "1-3, 5, 8-10" in the print dialog
	const UINT WM_PRINT_BACK_SIDES = WM_APP + 1;    // turning the sheets over by hand: print the backs

	// Background rendering: a slice of rendering per timer tick. Timer messages come only
	// when there is no input to handle, so the program stays responsive.
	const int kRenderSliceMs = 30;

	// Animation
	const UINT kAnimationInterval = 10;     // ms; the actual rate is limited by the timer resolution
	const double kScrollTimeConstant = 0.07;    // s
	const double kZoomTimeConstant = 0.06;      // s

	double ClampZoom(double dZoom)
	{
		return (std::min)((std::max)(dZoom, kMinZoom), kMaxZoom);
	}

	COLORREF BlendColor(COLORREF clrFrom, COLORREF clrTo, double dAmount)
	{
		auto mix = [dAmount](int a, int b) { return static_cast<int>(a + (b - a) * dAmount + 0.5); };
		return RGB(mix(GetRValue(clrFrom), GetRValue(clrTo)), mix(GetGValue(clrFrom), GetGValue(clrTo)),
			mix(GetBValue(clrFrom), GetBValue(clrTo)));
	}

	// Fills the area between two nested rectangles
	void FillRing(CDC* pDC, const CRect& rcOuter, const CRect& rcInner, COLORREF color)
	{
		pDC->FillSolidRect(rcOuter.left, rcOuter.top, rcOuter.Width(), rcInner.top - rcOuter.top, color);
		pDC->FillSolidRect(rcOuter.left, rcInner.bottom, rcOuter.Width(), rcOuter.bottom - rcInner.bottom, color);
		pDC->FillSolidRect(rcOuter.left, rcInner.top, rcInner.left - rcOuter.left, rcInner.Height(), color);
		pDC->FillSolidRect(rcInner.right, rcInner.top, rcOuter.right - rcInner.right, rcInner.Height(), color);
	}

	COLORREF GetBackgroundColor()
	{
		return theApp.m_bNightMode ? kNightBackground : kBackground;
	}

	// Shown where a page has not been rendered yet
	COLORREF GetPaperColor()
	{
		return theApp.m_bNightMode ? kNightPaper : RGB(255, 255, 255);
	}

	// Soft drop shadow and a thin border around a page
	void DrawPageShadow(CDC* pDC, const CRect& rcPage)
	{
		const COLORREF clrBack = GetBackgroundColor();
		CRect rcShadow = rcPage;
		rcShadow.OffsetRect(kShadowOffset);
		for (int i = kShadowSize; i >= 1; i--)
		{
			const double dFade = 1.0 - (i - 1) / static_cast<double>(kShadowSize);
			CRect rcOuter = rcShadow, rcInner = rcShadow;
			rcOuter.InflateRect(i, i);
			rcInner.InflateRect(i - 1, i - 1);
			FillRing(pDC, rcOuter, rcInner, BlendColor(clrBack, RGB(0, 0, 0), kShadowStrength * dFade * dFade));
		}

		CRect rcBorder = rcPage;
		rcBorder.InflateRect(1, 1);
		FillRing(pDC, rcBorder, rcPage, BlendColor(clrBack, RGB(0, 0, 0), 0.3));
	}

	// Copies a top-down BGRx PDFium bitmap to the DC, stretching it if needed
	void BlitBitmap(CDC* pDC, FPDF_BITMAP bitmap, const CRect& rcDest)
	{
		const int cx = FPDFBitmap_GetWidth(bitmap);
		const int cy = FPDFBitmap_GetHeight(bitmap);
		ASSERT(FPDFBitmap_GetStride(bitmap) == cx * 4);

		BITMAPINFO bmi = {};
		bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		bmi.bmiHeader.biWidth = cx;
		bmi.bmiHeader.biHeight = -cy;   // top-down
		bmi.bmiHeader.biPlanes = 1;
		bmi.bmiHeader.biBitCount = 32;
		bmi.bmiHeader.biCompression = BI_RGB;

		::StretchDIBits(pDC->GetSafeHdc(), rcDest.left, rcDest.top, rcDest.Width(), rcDest.Height(),
			0, 0, cx, cy, FPDFBitmap_GetBuffer(bitmap), &bmi, DIB_RGB_COLORS, SRCCOPY);
	}

	LONGLONG GetPerformanceCounter()
	{
		LARGE_INTEGER li;
		::QueryPerformanceCounter(&li);
		return li.QuadPart;
	}

#ifndef SPI_GETCLIENTAREAANIMATION
#define SPI_GETCLIENTAREAANIMATION 0x1042   // Windows Vista and later
#endif
#ifndef SPI_GETWHEELSCROLLCHARS
#define SPI_GETWHEELSCROLLCHARS 0x006C      // Windows Vista and later
#endif
#ifndef WM_MOUSEHWHEEL
#define WM_MOUSEHWHEEL 0x020E               // Windows Vista and later (tilt wheels, touchpads)
#endif

	// "Animate controls and elements inside windows" in the system settings.
	// Windows XP has no such setting: the call fails and animations stay on.
	BOOL SystemAnimationsEnabled()
	{
		BOOL bEnabled = TRUE;
		if (!::SystemParametersInfo(SPI_GETCLIENTAREAANIMATION, 0, &bEnabled, 0))
			bEnabled = TRUE;
		return bEnabled;
	}
}


// CRibbonPDFView

IMPLEMENT_DYNCREATE(CRibbonPDFView, CScrollView)

static const UINT WM_FINDREPLACE = ::RegisterWindowMessage(FINDMSGSTRING);

BEGIN_MESSAGE_MAP(CRibbonPDFView, CScrollView)
	// Standard printing commands
	ON_COMMAND(ID_FILE_PRINT, &CView::OnFilePrint)
	ON_COMMAND(ID_FILE_PRINT_DIRECT, &CView::OnFilePrint)
	ON_COMMAND(ID_FILE_PRINT_PREVIEW, &CRibbonPDFView::OnFilePrintPreview)
	ON_COMMAND(ID_FILE_PRINT_CURRENT, &CRibbonPDFView::OnFilePrintCurrent)
	ON_MESSAGE(WM_PRINT_BACK_SIDES, &CRibbonPDFView::OnPrintBackSides)
	ON_UPDATE_COMMAND_UI(ID_FILE_PRINT, &CRibbonPDFView::OnUpdatePrint)
	ON_UPDATE_COMMAND_UI(ID_FILE_PRINT_DIRECT, &CRibbonPDFView::OnUpdatePrint)
	ON_UPDATE_COMMAND_UI(ID_FILE_PRINT_PREVIEW, &CRibbonPDFView::OnUpdatePrint)
	ON_UPDATE_COMMAND_UI(ID_FILE_PRINT_CURRENT, &CRibbonPDFView::OnUpdatePrint)
	ON_WM_CONTEXTMENU()
	ON_WM_RBUTTONUP()
	ON_WM_ERASEBKGND()
	ON_WM_SIZE()
	ON_WM_DESTROY()
	ON_WM_TIMER()
	ON_WM_KEYDOWN()
	ON_WM_MOUSEWHEEL()
	ON_MESSAGE(WM_MOUSEHWHEEL, &CRibbonPDFView::OnMouseHWheel)
	ON_WM_LBUTTONDOWN()
	ON_WM_LBUTTONUP()
	ON_WM_MBUTTONDOWN()
	ON_WM_MBUTTONUP()
	ON_WM_LBUTTONDBLCLK()
	ON_WM_MOUSEMOVE()
	ON_WM_CAPTURECHANGED()
	ON_WM_SETCURSOR()
	ON_REGISTERED_MESSAGE(WM_FINDREPLACE, &CRibbonPDFView::OnFindReplace)
	// Navigation
	ON_COMMAND(ID_VIEW_FIRST_PAGE, &CRibbonPDFView::OnFirstPage)
	ON_COMMAND(ID_VIEW_PREV_PAGE, &CRibbonPDFView::OnPrevPage)
	ON_COMMAND(ID_VIEW_NEXT_PAGE, &CRibbonPDFView::OnNextPage)
	ON_COMMAND(ID_VIEW_LAST_PAGE, &CRibbonPDFView::OnLastPage)
	ON_UPDATE_COMMAND_UI(ID_VIEW_FIRST_PAGE, &CRibbonPDFView::OnUpdateFirstPrevPage)
	ON_UPDATE_COMMAND_UI(ID_VIEW_PREV_PAGE, &CRibbonPDFView::OnUpdateFirstPrevPage)
	ON_UPDATE_COMMAND_UI(ID_VIEW_NEXT_PAGE, &CRibbonPDFView::OnUpdateNextLastPage)
	ON_UPDATE_COMMAND_UI(ID_VIEW_LAST_PAGE, &CRibbonPDFView::OnUpdateNextLastPage)
	// Zoom
	ON_COMMAND(ID_VIEW_ZOOM_IN, &CRibbonPDFView::OnZoomIn)
	ON_COMMAND(ID_VIEW_ZOOM_OUT, &CRibbonPDFView::OnZoomOut)
	ON_COMMAND(ID_VIEW_ZOOM_ACTUAL, &CRibbonPDFView::OnZoomActual)
	ON_COMMAND(ID_VIEW_FIT_WIDTH, &CRibbonPDFView::OnFitWidth)
	ON_COMMAND(ID_VIEW_FIT_PAGE, &CRibbonPDFView::OnFitPage)
	ON_UPDATE_COMMAND_UI(ID_VIEW_ZOOM_IN, &CRibbonPDFView::OnUpdateZoomIn)
	ON_UPDATE_COMMAND_UI(ID_VIEW_ZOOM_OUT, &CRibbonPDFView::OnUpdateZoomOut)
	ON_UPDATE_COMMAND_UI(ID_VIEW_ZOOM_ACTUAL, &CRibbonPDFView::OnUpdateHasPages)
	ON_UPDATE_COMMAND_UI(ID_VIEW_FIT_WIDTH, &CRibbonPDFView::OnUpdateFitWidth)
	ON_UPDATE_COMMAND_UI(ID_VIEW_FIT_PAGE, &CRibbonPDFView::OnUpdateFitPage)
	// Rotation
	ON_COMMAND(ID_VIEW_ROTATE_LEFT, &CRibbonPDFView::OnRotateLeft)
	ON_COMMAND(ID_VIEW_ROTATE_RIGHT, &CRibbonPDFView::OnRotateRight)
	ON_UPDATE_COMMAND_UI(ID_VIEW_ROTATE_LEFT, &CRibbonPDFView::OnUpdateHasPages)
	ON_UPDATE_COMMAND_UI(ID_VIEW_ROTATE_RIGHT, &CRibbonPDFView::OnUpdateHasPages)
	// Page layout
	ON_COMMAND_RANGE(ID_VIEW_SINGLE_PAGE, ID_VIEW_TWO_PAGES, &CRibbonPDFView::OnViewPageLayout)
	ON_UPDATE_COMMAND_UI_RANGE(ID_VIEW_SINGLE_PAGE, ID_VIEW_TWO_PAGES, &CRibbonPDFView::OnUpdateViewPageLayout)
	ON_COMMAND(ID_VIEW_FAST_RENDERING, &CRibbonPDFView::OnViewFastRendering)
	ON_UPDATE_COMMAND_UI(ID_VIEW_FAST_RENDERING, &CRibbonPDFView::OnUpdateViewFastRendering)
	// Search and text
	ON_COMMAND(ID_EDIT_FIND, &CRibbonPDFView::OnEditFind)
	ON_COMMAND(ID_EDIT_FIND_NEXT, &CRibbonPDFView::OnEditFindNext)
	ON_COMMAND(ID_EDIT_FIND_PREV, &CRibbonPDFView::OnEditFindPrev)
	ON_UPDATE_COMMAND_UI(ID_EDIT_FIND, &CRibbonPDFView::OnUpdateHasPages)
	ON_UPDATE_COMMAND_UI(ID_EDIT_FIND_NEXT, &CRibbonPDFView::OnUpdateHasPages)
	ON_UPDATE_COMMAND_UI(ID_EDIT_FIND_PREV, &CRibbonPDFView::OnUpdateHasPages)
	ON_COMMAND(ID_EDIT_COPY, &CRibbonPDFView::OnEditCopy)
	ON_UPDATE_COMMAND_UI(ID_EDIT_COPY, &CRibbonPDFView::OnUpdateEditCopy)
	ON_COMMAND(ID_EDIT_SELECT_ALL, &CRibbonPDFView::OnEditSelectAll)
	ON_UPDATE_COMMAND_UI(ID_EDIT_SELECT_ALL, &CRibbonPDFView::OnUpdateHasPages)
	// Comments
	ON_COMMAND(ID_ANNOT_HIGHLIGHT, &CRibbonPDFView::OnAnnotHighlight)
	ON_COMMAND(ID_ANNOT_UNDERLINE, &CRibbonPDFView::OnAnnotUnderline)
	ON_COMMAND(ID_ANNOT_STRIKEOUT, &CRibbonPDFView::OnAnnotStrikeout)
	ON_UPDATE_COMMAND_UI(ID_ANNOT_HIGHLIGHT, &CRibbonPDFView::OnUpdateTextMarkup)
	ON_UPDATE_COMMAND_UI(ID_ANNOT_UNDERLINE, &CRibbonPDFView::OnUpdateTextMarkup)
	ON_UPDATE_COMMAND_UI(ID_ANNOT_STRIKEOUT, &CRibbonPDFView::OnUpdateTextMarkup)
	ON_COMMAND(ID_ANNOT_NOTE, &CRibbonPDFView::OnAnnotNote)
	ON_UPDATE_COMMAND_UI(ID_ANNOT_NOTE, &CRibbonPDFView::OnUpdateAnnotNote)
	ON_COMMAND(ID_ANNOT_ADD_TEXT, &CRibbonPDFView::OnAnnotAddText)
	ON_UPDATE_COMMAND_UI(ID_ANNOT_ADD_TEXT, &CRibbonPDFView::OnUpdateAnnotAddText)
	ON_COMMAND(ID_ANNOT_DELETE, &CRibbonPDFView::OnAnnotDelete)
	ON_UPDATE_COMMAND_UI(ID_ANNOT_DELETE, &CRibbonPDFView::OnUpdateAnnotDelete)
END_MESSAGE_MAP()

// CRibbonPDFView construction/destruction

CRibbonPDFView::CRibbonPDFView() noexcept
	: m_zoomMode(ZoomMode::FitWidth)
	, m_dZoom(1.0)
	, m_nRotation(0)
	, m_nCurPage(0)
	, m_nShownPage(0)
	, m_bTimerActive(FALSE)
	, m_bInLayout(FALSE)
	, m_bitmapCache(static_cast<size_t>(theApp.m_nPageCacheMB) * 1024 * 1024)
	, m_bRenderTimer(FALSE)
	, m_bScrollAnimating(FALSE)
	, m_dScrollY(0)
	, m_dScrollTargetY(0)
	, m_bZoomAnimating(FALSE)
	, m_dZoomTarget(1.0)
	, m_zoomAnchor()
	, m_llLastFrame(0)
	, m_pFindDlg(nullptr)
	, m_dwFindFlags(0)
	, m_matchPos{ -1, 0 }
	, m_nMatchLength(0)
	, m_bSearching(FALSE)
	, m_bSearchForward(TRUE)
	, m_nSearchStartPage(0)
	, m_nSearchStep(0)
	, m_selAnchor{ -1, 0 }
	, m_selFocus{ -1, 0 }
	, m_bTracking(FALSE)
	, m_bDragged(FALSE)
	, m_bClickOnLink(FALSE)
	, m_bPanning(FALSE)
	, m_nSelAnnotPage(-1)
	, m_nSelAnnotIndex(-1)
	, m_bNoteMode(FALSE)
	, m_bTextMode(FALSE)
	, m_nSelTextPage(-1)
	, m_nSelTextId(-1)
	, m_bMovingText(FALSE)
	, m_bTextDragged(FALSE)
	, m_sizeTextMove(0, 0)
	, m_bPrintCurrentPage(FALSE)
	, m_nManualDuplexPass(0)
	, m_nManualDuplexEdge(DMDUP_VERTICAL)
{
	HDC hdcScreen = ::GetDC(nullptr);
	m_dPixelsPerPoint = ::GetDeviceCaps(hdcScreen, LOGPIXELSX) / 72.0;
	::ReleaseDC(nullptr, hdcScreen);
}

CRibbonPDFView::~CRibbonPDFView()
{
}

void CRibbonPDFView::OnInitialUpdate()
{
	// Called for every opened document: start at the first page
	StopAnimations();
	StopSearch();
	CancelRendering();
	m_bitmapCache.Clear();
	m_zoomMode = ZoomMode::FitWidth;
	m_dZoom = 1.0;
	m_nRotation = 0;
	m_nCurPage = 0;
	m_nShownPage = 0;
	StopPanning();
	ResetSearch();
	ClearSelection();
	m_nSelAnnotPage = m_nSelAnnotIndex = -1;
	m_nSelTextPage = m_nSelTextId = -1;
	m_bNoteMode = m_bTextMode = FALSE;
	m_bMovingText = FALSE;

	CMainFrame* pFrame = DYNAMIC_DOWNCAST(CMainFrame, GetParentFrame());
	if (pFrame != nullptr)
		pFrame->OnDocumentChanged(GetDocument());

	RecalcLayout();
	ScrollToClamped(CPoint(0, 0));
	UpdateStatusBar();

	CScrollView::OnInitialUpdate();
}

void CRibbonPDFView::OnUpdate(CView* pSender, LPARAM lHint, CObject* pHint)
{
	if (lHint >= CRibbonPDFDoc::kHintPageChanged)
	{
		// The comments of a page changed: render it again
		const int nPage = static_cast<int>(lHint - CRibbonPDFDoc::kHintPageChanged);
		m_bitmapCache.RemovePage(nPage);
		m_renderQueue.erase(std::remove_if(m_renderQueue.begin(), m_renderQueue.end(),
			[nPage](const RenderRequest& request) { return request.nPage == nPage; }), m_renderQueue.end());

		// Added text changes the characters of the page: what refers to them is out of date
		m_pageMatches.erase(nPage);
		if (m_matchPos.nPage == nPage)
			m_matchPos.nPage = -1;
		if (HasSelection() && (std::min)(m_selAnchor, m_selFocus).nPage <= nPage
			&& (std::max)(m_selAnchor, m_selFocus).nPage >= nPage)
			ClearSelection();
		Invalidate();

		CMainFrame* pFrame = DYNAMIC_DOWNCAST(CMainFrame, GetParentFrame());
		if (pFrame != nullptr)
			pFrame->OnPageContentChanged(nPage);
		return;
	}

	CScrollView::OnUpdate(pSender, lHint, pHint);
}

void CRibbonPDFView::OnDestroy()
{
	StopAnimations();
	StopSearch();
	CancelRendering();
	if (m_pFindDlg != nullptr)
		m_pFindDlg->DestroyWindow();   // deletes itself

	CScrollView::OnDestroy();
}

// CRibbonPDFView layout

BOOL CRibbonPDFView::IsSinglePageLayout()
{
	return theApp.m_nPageLayout == CRibbonPDFApp::kSinglePage;
}

int CRibbonPDFView::GetPagesPerRow()
{
	return (theApp.m_nPageLayout == CRibbonPDFApp::kTwoPages) ? 2 : 1;
}

CSize CRibbonPDFView::GetPagePixelSize(int nPage) const
{
	const FS_SIZEF& size = GetDocument()->GetPageSize(nPage);
	const double dScale = m_dZoom * m_dPixelsPerPoint;
	const int cx = (std::max)(1, static_cast<int>(size.width * dScale + 0.5));
	const int cy = (std::max)(1, static_cast<int>(size.height * dScale + 0.5));
	return (m_nRotation % 2 == 0) ? CSize(cx, cy) : CSize(cy, cx);
}

int CRibbonPDFView::FindPageAt(int y) const
{
	// The first page whose row bottom (including the gap below it) is below y
	auto it = std::lower_bound(m_rowBottoms.begin(), m_rowBottoms.end(), y,
		[](int nRowBottom, int yPos) { return nRowBottom + kPageGap <= yPos; });
	if (it == m_rowBottoms.end())
		return GetRowStart(static_cast<int>(m_rowBottoms.size()) - 1);
	return static_cast<int>(it - m_rowBottoms.begin());
}

int CRibbonPDFView::FindPageNear(CPoint ptScroll) const
{
	int nPage = FindPageAt(ptScroll.y);
	const int nRowEnd = (std::min)(nPage + GetPagesPerRow(), static_cast<int>(m_pageRects.size()));
	while (nPage + 1 < nRowEnd && ptScroll.x >= m_pageRects[nPage].right + kPageGap / 2)
		nPage++;
	return nPage;
}

int CRibbonPDFView::PageFromPoint(CPoint ptScroll) const
{
	if (!HasPages())
		return -1;
	const int nPage = FindPageNear(ptScroll);
	return m_pageRects[nPage].PtInRect(ptScroll) ? nPage : -1;
}

// GetScrollLimit() cannot be trusted while a scroll bar is hidden: CScrollView leaves the
// old range in it, which can even give a negative limit. ScrollToPosition() clamps to that
// limit and would scroll the pages out of the window, so the position is clamped here.
int CRibbonPDFView::GetScrollMax(int nBar)
{
	const DWORD dwBarStyle = (nBar == SB_VERT) ? WS_VSCROLL : WS_HSCROLL;
	return (GetStyle() & dwBarStyle) != 0 ? (std::max)(GetScrollLimit(nBar), 0) : 0;
}

void CRibbonPDFView::ScrollToClamped(CPoint pt)
{
	pt.x = (std::max)(0, (std::min)(static_cast<int>(pt.x), GetScrollMax(SB_HORZ)));
	pt.y = (std::max)(0, (std::min)(static_cast<int>(pt.y), GetScrollMax(SB_VERT)));
	ScrollToDevicePosition(pt);     // MM_TEXT: scroll positions are in pixels
}

CPoint CRibbonPDFView::GetClientCenter() const
{
	CRect rcClient;
	GetClientRect(&rcClient);
	return rcClient.CenterPoint();
}

void CRibbonPDFView::UpdateFitZoom()
{
	CRibbonPDFDoc* pDoc = GetDocument();
	const int nPages = pDoc->GetPageCount();
	if (nPages == 0)
		return;

	// Measure the client area as if there were a vertical scroll bar and no horizontal one,
	// so that the result does not change when the scroll bars appear or disappear
	CRect rcClient;
	GetClientRect(&rcClient);
	int cx = rcClient.Width();
	int cy = rcClient.Height();
	const DWORD dwStyle = GetStyle();
	if ((dwStyle & WS_VSCROLL) == 0)
		cx -= ::GetSystemMetrics(SM_CXVSCROLL);
	if ((dwStyle & WS_HSCROLL) != 0)
		cy += ::GetSystemMetrics(SM_CYHSCROLL);
	cx -= 2 * kMargin;
	cy -= 2 * kMargin;
	if (cx <= 0 || cy <= 0)
		return;

	// Sizes of a row of pages in points, without the gaps between the pages
	const bool bSwap = (m_nRotation % 2) != 0;
	const int nPerRow = GetPagesPerRow();
	auto measureRow = [&](int nFirst, double& dWidth, double& dHeight)
	{
		dWidth = dHeight = 0;
		for (int i = nFirst; i < (std::min)(nFirst + nPerRow, nPages); i++)
		{
			const FS_SIZEF& size = pDoc->GetPageSize(i);
			dWidth += bSwap ? size.height : size.width;
			dHeight = (std::max)(dHeight, static_cast<double>(bSwap ? size.width : size.height));
		}
		return (std::min)(nPerRow, nPages - nFirst);    // pages in the row
	};

	double dZoom;
	if (m_zoomMode == ZoomMode::FitWidth)
	{
		// The widest row; in the single page layout only the shown page counts
		const int nFirst = IsSinglePageLayout() ? (std::min)(m_nShownPage, nPages - 1) : 0;
		const int nLast = IsSinglePageLayout() ? nFirst : nPages - 1;
		double dBestZoom = 0;
		for (int i = nFirst; i <= nLast; i += nPerRow)
		{
			double dWidth, dHeight;
			const int nInRow = measureRow(i, dWidth, dHeight);
			const double dRowZoom = (cx - (nInRow - 1) * kPageGap) / (dWidth * m_dPixelsPerPoint);
			if (i == nFirst || dRowZoom < dBestZoom)
				dBestZoom = dRowZoom;
		}
		dZoom = dBestZoom;
	}
	else
	{
		double dWidth, dHeight;
		const int nInRow = measureRow(GetRowStart((std::min)(m_nCurPage, nPages - 1)), dWidth, dHeight);
		dZoom = (std::min)((cx - (nInRow - 1) * kPageGap) / (dWidth * m_dPixelsPerPoint),
			cy / (dHeight * m_dPixelsPerPoint));
	}
	m_dZoom = ClampZoom(dZoom);
}

void CRibbonPDFView::RecalcLayout()
{
	const int nPages = GetDocument()->GetPageCount();
	const int nPerRow = GetPagesPerRow();
	const BOOL bSinglePage = IsSinglePageLayout();
	m_nShownPage = (std::max)((std::min)(m_nShownPage, nPages - 1), 0);
	std::vector<CSize> pageSizes(nPages);

	m_bInLayout = TRUE;
	m_failedPages.clear();  // a render that failed at one size (out of memory) may work at another

	// Showing or hiding a scroll bar changes the width the pages are centered in,
	// so lay out once more if the client area changed
	for (int nPass = 0; nPass < 2; nPass++)
	{
		if (m_zoomMode != ZoomMode::Custom)
			UpdateFitZoom();

		CRect rcClient;
		GetClientRect(&rcClient);

		// Rows of pages: widths include the gaps between the pages of a row
		auto isShown = [&](int nPage) { return !bSinglePage || nPage == m_nShownPage; };
		int cxMaxRow = 0;
		for (int i = 0; i < nPages; i += nPerRow)
		{
			int cxRow = -kPageGap;
			for (int j = i; j < (std::min)(i + nPerRow, nPages); j++)
			{
				pageSizes[j] = GetPagePixelSize(j);
				cxRow += pageSizes[j].cx + kPageGap;
			}
			if (isShown(i))
				cxMaxRow = (std::max)(cxMaxRow, cxRow);
		}

		const int cxTotal = (std::max)(static_cast<int>(rcClient.Width()), cxMaxRow + 2 * kMargin);
		m_pageRects.resize(nPages);
		m_rowBottoms.resize(nPages);
		int y = kMargin;
		for (int i = 0; i < nPages; i += nPerRow)
		{
			const int nRowEnd = (std::min)(i + nPerRow, nPages);
			if (!isShown(i))
			{
				// Out of reach of anything on screen; FindPageAt() still works
				const int yFar = (i < m_nShownPage) ? -kFarAway : kFarAway;
				m_pageRects[i] = CRect(CPoint(0, yFar), pageSizes[i]);
				m_rowBottoms[i] = m_pageRects[i].bottom;
				continue;
			}

			int cxRow = -kPageGap, cyRow = 0;
			for (int j = i; j < nRowEnd; j++)
			{
				cxRow += pageSizes[j].cx + kPageGap;
				cyRow = (std::max)(cyRow, static_cast<int>(pageSizes[j].cy));
			}
			int x = (cxTotal - cxRow) / 2;
			for (int j = i; j < nRowEnd; j++)
			{
				m_pageRects[j] = CRect(CPoint(x, y), pageSizes[j]);
				m_rowBottoms[j] = y + cyRow;
				x += pageSizes[j].cx + kPageGap;
			}
			y += cyRow + kPageGap;
		}

		CSize sizeTotal(0, 0);
		if (nPages > 0)
			sizeTotal = CSize(cxMaxRow + 2 * kMargin, y - kPageGap + kMargin);
		const CSize sizePage((std::max)(rcClient.Width() - kLineStep, kLineStep),
			(std::max)(rcClient.Height() - kLineStep, kLineStep));
		SetScrollSizes(MM_TEXT, sizeTotal, sizePage, CSize(kLineStep, kLineStep));

		CRect rcNewClient;
		GetClientRect(&rcNewClient);
		if (rcNewClient.Size() == rcClient.Size())
			break;
	}

	m_bInLayout = FALSE;
	Invalidate();
}

void CRibbonPDFView::ShowPage(int nPage)
{
	if (IsSinglePageLayout() && nPage != m_nShownPage && nPage >= 0 && nPage < static_cast<int>(m_pageRects.size()))
	{
		m_nShownPage = nPage;
		m_nCurPage = nPage;     // "fit page" fits this page
		RecalcLayout();
	}
}

void CRibbonPDFView::SetPageLayout(int nLayout)
{
	if (nLayout == theApp.m_nPageLayout)
		return;

	StopAnimations();
	theApp.SetPageLayout(nLayout);
	if (!HasPages())
		return;

	const int nPage = m_nCurPage;
	m_nShownPage = nPage;
	RecalcLayout();
	GoToPage(nPage);
}

// Single page layout: scrolling past the top or the bottom of the page turns it.
// nDirection > 0 goes to the next page.
BOOL CRibbonPDFView::FlipPageAtEdge(int nDirection)
{
	if (!IsSinglePageLayout() || !HasPages() || nDirection == 0)
		return FALSE;

	const double dPos = m_bScrollAnimating ? m_dScrollTargetY : GetScrollPosition().y;
	const int nLast = static_cast<int>(m_pageRects.size()) - 1;
	if (nDirection > 0 && dPos >= GetScrollMax(SB_VERT) && m_nShownPage < nLast)
	{
		GoToPage(m_nShownPage + 1);
		return TRUE;
	}
	if (nDirection < 0 && dPos <= 0 && m_nShownPage > 0)
	{
		GoToPage(m_nShownPage - 1);
		ScrollToClamped(CPoint(GetScrollPosition().x, GetScrollMax(SB_VERT)));   // its bottom
		return TRUE;
	}
	return FALSE;
}

CRibbonPDFView::ViewAnchor CRibbonPDFView::GetAnchor(CPoint ptClient) const
{
	ViewAnchor anchor = { -1, 0.0, 0.0, ptClient };
	if (!HasPages())
		return anchor;

	const CPoint ptScroll = GetScrollPosition();
	const CPoint ptDoc(ptScroll.x + ptClient.x, ptScroll.y + ptClient.y);
	anchor.nPage = FindPageNear(ptDoc);
	const CRect& rcPage = m_pageRects[anchor.nPage];
	anchor.fx = (ptDoc.x - rcPage.left) / static_cast<double>(rcPage.Width());
	anchor.fy = (ptDoc.y - rcPage.top) / static_cast<double>(rcPage.Height());
	return anchor;
}

void CRibbonPDFView::RestoreAnchor(const ViewAnchor& anchor)
{
	if (anchor.nPage < 0 || anchor.nPage >= static_cast<int>(m_pageRects.size()))
		return;

	const CRect& rcPage = m_pageRects[anchor.nPage];
	const int x = rcPage.left + static_cast<int>(anchor.fx * rcPage.Width());
	const int y = rcPage.top + static_cast<int>(anchor.fy * rcPage.Height());
	ScrollToClamped(CPoint(x - anchor.ptClient.x, y - anchor.ptClient.y));  // clamps to the scroll range
}

void CRibbonPDFView::UpdateCurrentPage()
{
	if (!HasPages())
	{
		m_nCurPage = 0;
		return;
	}

	if (IsSinglePageLayout())
	{
		m_nCurPage = m_nShownPage;
		return;
	}

	// Scrolled to the very end: the last page cannot get any higher, so treat it as current
	const int nScrollLimit = GetScrollMax(SB_VERT);
	if (nScrollLimit > 0 && GetScrollPosition().y >= nScrollLimit)
	{
		m_nCurPage = static_cast<int>(m_pageRects.size()) - 1;
		return;
	}

	// Otherwise the current page is the one taking up the most of the window height
	CRect rcView;
	GetClientRect(&rcView);
	rcView.OffsetRect(GetScrollPosition());

	int nBest = FindPageAt(rcView.top);
	int nBestHeight = -1;
	for (int i = nBest; i < static_cast<int>(m_pageRects.size()) && m_pageRects[i].top < rcView.bottom; i++)
	{
		CRect rcVisible;
		rcVisible.IntersectRect(m_pageRects[i], rcView);
		if (rcVisible.Height() > nBestHeight)
		{
			nBest = i;
			nBestHeight = rcVisible.Height();
		}
	}
	m_nCurPage = nBest;
}

void CRibbonPDFView::UpdateStatusBar()
{
	CMainFrame* pFrame = DYNAMIC_DOWNCAST(CMainFrame, GetParentFrame());
	if (pFrame == nullptr)
		return;

	CString strPage, strZoom;
	if (HasPages())
	{
		CString strFormat;
		const CString strLabel = GetDocument()->GetPageLabel(m_nCurPage);
		if (strLabel.IsEmpty())
		{
			VERIFY(strFormat.LoadString(IDS_STATUS_PAGE));
			strPage.Format(strFormat, m_nCurPage + 1, static_cast<int>(m_pageRects.size()));
		}
		else
		{
			VERIFY(strFormat.LoadString(IDS_STATUS_PAGE_LABEL));
			strPage.Format(strFormat, static_cast<LPCTSTR>(strLabel), m_nCurPage + 1, static_cast<int>(m_pageRects.size()));
		}
		VERIFY(strFormat.LoadString(IDS_STATUS_ZOOM));
		strZoom.Format(strFormat, static_cast<int>(m_dZoom * 100 + 0.5));
	}
	else
	{
		VERIFY(strPage.LoadString(IDS_STATUS_PANE1));
		VERIFY(strZoom.LoadString(IDS_STATUS_PANE2));
	}

	pFrame->SetStatusPaneText(ID_STATUSBAR_PANE1, strPage);
	pFrame->SetStatusPaneText(ID_STATUSBAR_PANE2, strZoom);
	pFrame->OnCurrentPageChanged(HasPages() ? m_nCurPage : -1);
}

void CRibbonPDFView::ScrollToShow(const CRect& rcScroll)
{
	CRect rcView;
	GetClientRect(&rcView);
	rcView.OffsetRect(GetScrollPosition());

	CRect rcCommon;
	rcCommon.IntersectRect(rcView, rcScroll);
	if (rcCommon == rcScroll)
		return;     // already fully visible

	// Put the rectangle at a third of the window height and center it horizontally if needed
	CPoint pt = GetScrollPosition();
	pt.y = rcScroll.top - rcView.Height() / 3;
	if (rcScroll.left < rcView.left || rcScroll.right > rcView.right)
		pt.x = rcScroll.CenterPoint().x - rcView.Width() / 2;

	StopAnimations();
	ScrollToClamped(pt);
	UpdateCurrentPage();
	UpdateStatusBar();
}

// CRibbonPDFView navigation, zoom and rotation

void CRibbonPDFView::GoToPage(int nPage)
{
	if (!HasPages())
		return;

	StopAnimations();
	m_nCurPage = (std::min)((std::max)(nPage, 0), static_cast<int>(m_pageRects.size()) - 1);
	ShowPage(m_nCurPage);
	ScrollToClamped(CPoint(GetScrollPosition().x, m_pageRects[m_nCurPage].top - kPageGap));
	UpdateStatusBar();
}

void CRibbonPDFView::GoToDest(FPDF_DEST dest)
{
	CRibbonPDFDoc* pDoc = GetDocument();
	const int nPage = FPDFDest_GetDestPageIndex(pDoc->GetHandle(), dest);
	if (nPage < 0 || nPage >= static_cast<int>(m_pageRects.size()))
		return;

	FPDF_BOOL bHasX = FALSE, bHasY = FALSE, bHasZoom = FALSE;
	FS_FLOAT x = 0, y = 0, zoom = 0;
	FPDF_PAGE page = pDoc->GetPage(nPage);
	if (page == nullptr || !FPDFDest_GetLocationInPage(dest, &bHasX, &bHasY, &bHasZoom, &x, &y, &zoom) || !bHasY)
	{
		GoToPage(nPage);
		return;
	}

	// Scroll so that the destination point is at the top of the window
	StopAnimations();
	ShowPage(nPage);
	page = pDoc->GetPage(nPage);    // showing the page may have loaded others
	if (page == nullptr)
		return;
	const CRect& rcPage = m_pageRects[nPage];
	int xDevice = 0, yDevice = 0;
	FPDF_PageToDevice(page, rcPage.left, rcPage.top, rcPage.Width(), rcPage.Height(), m_nRotation,
		bHasX ? x : 0, y, &xDevice, &yDevice);

	m_nCurPage = nPage;
	ScrollToClamped(CPoint(GetScrollPosition().x, yDevice - kPageGap));
	UpdateStatusBar();
}

void CRibbonPDFView::SetPageCacheSize(int nMegabytes)
{
	m_bitmapCache.SetLimit(static_cast<size_t>(nMegabytes) * 1024 * 1024);
}

void CRibbonPDFView::SetZoom(double dZoom, ZoomMode mode, CPoint ptAnchor)
{
	if (!HasPages())
		return;

	StopAnimations();
	const ViewAnchor anchor = GetAnchor(ptAnchor);
	m_zoomMode = mode;
	m_dZoom = ClampZoom(dZoom);
	RecalcLayout();

	if (mode == ZoomMode::FitPage)
	{
		GoToPage(m_nCurPage);
	}
	else
	{
		RestoreAnchor(anchor);
		UpdateCurrentPage();
	}
	UpdateStatusBar();
}

void CRibbonPDFView::ApplyZoom(double dZoom, const ViewAnchor& anchor)
{
	m_dZoom = ClampZoom(dZoom);
	RecalcLayout();
	RestoreAnchor(anchor);
	UpdateCurrentPage();
	UpdateStatusBar();
}

void CRibbonPDFView::AnimateZoomTo(double dZoom, CPoint ptAnchor)
{
	if (!HasPages())
		return;

	if (!SmoothZoomEnabled())
	{
		SetZoom(dZoom, ZoomMode::Custom, ptAnchor);
		return;
	}

	// The anchor is taken from what is on screen now, even in the middle of an animation
	m_bScrollAnimating = FALSE;
	m_zoomAnchor = GetAnchor(ptAnchor);
	m_zoomMode = ZoomMode::Custom;
	m_dZoomTarget = ClampZoom(dZoom);
	m_bZoomAnimating = TRUE;
	StartAnimationTimer();
}

double CRibbonPDFView::GetZoomStep(BOOL bZoomIn) const
{
	// Steps continue from where a running animation is heading
	const double dZoom = m_bZoomAnimating ? m_dZoomTarget : m_dZoom;
	if (bZoomIn)
	{
		for (double dLevel : kZoomLevels)
		{
			if (dLevel > dZoom * 1.001)
				return dLevel;
		}
		return kMaxZoom;
	}

	for (int i = _countof(kZoomLevels) - 1; i >= 0; i--)
	{
		if (kZoomLevels[i] < dZoom * 0.999)
			return kZoomLevels[i];
	}
	return kMinZoom;
}

void CRibbonPDFView::Rotate(int nQuarterTurns)
{
	if (!HasPages())
		return;

	StopAnimations();
	const int nPage = m_nCurPage;
	m_nRotation = (m_nRotation + nQuarterTurns + 4) % 4;
	RecalcLayout();
	GoToPage(nPage);
}

// CRibbonPDFView animation

// Both can be turned off in the View tab, e.g. on slow computers
BOOL CRibbonPDFView::SmoothScrollingEnabled()
{
	return theApp.m_bSmoothScrolling && SystemAnimationsEnabled();
}

BOOL CRibbonPDFView::SmoothZoomEnabled()
{
	return theApp.m_bSmoothZoom && SystemAnimationsEnabled();
}

void CRibbonPDFView::SmoothScrollBy(double dy)
{
	if (!HasPages() || FlipPageAtEdge(dy > 0 ? 1 : (dy < 0 ? -1 : 0)))
		return;

	if (!SmoothScrollingEnabled() || m_bZoomAnimating)
	{
		OnScrollBy(CSize(0, static_cast<int>(dy)));
		return;
	}

	if (!m_bScrollAnimating)
		m_dScrollY = m_dScrollTargetY = GetScrollPosition().y;

	const double dLimit = GetScrollMax(SB_VERT);
	m_dScrollTargetY = (std::min)((std::max)(m_dScrollTargetY + dy, 0.0), dLimit);
	m_bScrollAnimating = TRUE;
	StartAnimationTimer();
}

void CRibbonPDFView::ScrollHorizontally(int nWheelDelta)
{
	if (!HasPages())
		return;

	UINT nChars = 3;
	if (!::SystemParametersInfo(SPI_GETWHEELSCROLLCHARS, 0, &nChars, 0))
		nChars = 3;     // Windows XP has no such setting
	OnScrollBy(CSize(MulDiv(nWheelDelta, static_cast<int>(nChars) * kLineStep, WHEEL_DELTA), 0));
}

void CRibbonPDFView::StopAnimations()
{
	const BOOL bWasZooming = m_bZoomAnimating;
	m_bScrollAnimating = FALSE;
	m_bZoomAnimating = FALSE;
	if (m_bTimerActive)
	{
		KillTimer(kAnimationTimer);
		m_bTimerActive = FALSE;
	}
	if (bWasZooming)
		Invalidate();   // replace the stretched preview with sharp pages
}

void CRibbonPDFView::StartAnimationTimer()
{
	if (m_bTimerActive)
		return;

	m_llLastFrame = GetPerformanceCounter();
	SetTimer(kAnimationTimer, kAnimationInterval, nullptr);
	m_bTimerActive = TRUE;
}

void CRibbonPDFView::AnimationStep()
{
	LARGE_INTEGER liFrequency;
	::QueryPerformanceFrequency(&liFrequency);
	const LONGLONG llNow = GetPerformanceCounter();
	double dt = static_cast<double>(llNow - m_llLastFrame) / liFrequency.QuadPart;
	dt = (std::min)((std::max)(dt, 0.001), 0.1);
	m_llLastFrame = llNow;

	// Both animations approach their targets exponentially: fast at first, then easing out
	if (m_bZoomAnimating)
	{
		const double k = 1.0 - std::exp(-dt / kZoomTimeConstant);
		double dZoom = std::exp(std::log(m_dZoom) + (std::log(m_dZoomTarget) - std::log(m_dZoom)) * k);
		if (std::fabs(std::log(m_dZoomTarget / dZoom)) < 0.003)
		{
			dZoom = m_dZoomTarget;
			m_bZoomAnimating = FALSE;   // the next paint renders sharp pages
		}
		ApplyZoom(dZoom, m_zoomAnchor);
	}

	if (m_bScrollAnimating)
	{
		const double dLimit = GetScrollMax(SB_VERT);
		m_dScrollTargetY = (std::min)(m_dScrollTargetY, dLimit);
		const double k = 1.0 - std::exp(-dt / kScrollTimeConstant);
		m_dScrollY += (m_dScrollTargetY - m_dScrollY) * k;
		if (std::fabs(m_dScrollTargetY - m_dScrollY) < 0.5)
		{
			m_dScrollY = m_dScrollTargetY;
			m_bScrollAnimating = FALSE;
		}
		ScrollToClamped(CPoint(GetScrollPosition().x, static_cast<int>(std::floor(m_dScrollY + 0.5))));
		UpdateCurrentPage();
		UpdateStatusBar();
	}

	if (!m_bScrollAnimating && !m_bZoomAnimating)
	{
		KillTimer(kAnimationTimer);
		m_bTimerActive = FALSE;
	}
	UpdateWindow();
}

// CRibbonPDFView drawing

void CRibbonPDFView::OnDraw(CDC* pDC)
{
	CRibbonPDFDoc* pDoc = GetDocument();
	ASSERT_VALID(pDoc);
	if (!pDoc)
		return;

	CRect rcClip;
	pDC->GetClipBox(&rcClip);
	if (rcClip.IsRectEmpty())
		return;

	// Everything is painted into a buffer and copied to the screen at once, so there is no flicker
	CDC dcBuffer;
	CBitmap bmBuffer;
	if (!dcBuffer.CreateCompatibleDC(pDC) || !bmBuffer.CreateCompatibleBitmap(pDC, rcClip.Width(), rcClip.Height()))
		return;
	CBitmap* pOldBuffer = dcBuffer.SelectObject(&bmBuffer);
	dcBuffer.SetViewportOrg(-rcClip.left, -rcClip.top);     // draw in scroll coordinates
	dcBuffer.FillSolidRect(rcClip, GetBackgroundColor());

	if (HasPages() && static_cast<int>(m_pageRects.size()) == pDoc->GetPageCount())
	{
		CDC dcTile;
		dcTile.CreateCompatibleDC(pDC);
		HGDIOBJ hOldTile = dcTile.GetCurrentBitmap()->GetSafeHandle();

		const int nMargin = kShadowSize + 2;
		for (int i = FindPageAt(rcClip.top - nMargin);
			i < static_cast<int>(m_pageRects.size()) && m_pageRects[i].top - nMargin < rcClip.bottom; i++)
		{
			const CRect& rcPage = m_pageRects[i];
			DrawPageShadow(&dcBuffer, rcPage);

			CRect rcVisible;
			if (rcVisible.IntersectRect(rcPage, rcClip))
			{
				DrawPageContent(&dcBuffer, &dcTile, i, rcPage, rcVisible);
				DrawOverlays(&dcBuffer, i, rcPage);
			}
		}
		::SelectObject(dcTile.GetSafeHdc(), hOldTile);
	}

	pDC->BitBlt(rcClip.left, rcClip.top, rcClip.Width(), rcClip.Height(), &dcBuffer, rcClip.left, rcClip.top, SRCCOPY);
	dcBuffer.SelectObject(pOldBuffer);
}

void CRibbonPDFView::DrawPageContent(CDC* pDC, CDC* pTileDC, int nPage, const CRect& rcPage, const CRect& rcVisible)
{
	CRect rcLocal = rcVisible;
	rcLocal.OffsetRect(-rcPage.TopLeft());
	const CPageBitmapCache::Tile* pTile = m_bitmapCache.FindExact(nPage, rcPage.Size(), m_nRotation, rcLocal);
	if (pTile != nullptr)
	{
		::SelectObject(pTileDC->GetSafeHdc(), pTile->hBitmap);
		pDC->BitBlt(rcVisible.left, rcVisible.top, rcVisible.Width(), rcVisible.Height(), pTileDC,
			rcLocal.left - pTile->rcArea.left, rcLocal.top - pTile->rcArea.top, SRCCOPY);
		return;
	}

	// Not rendered at this size yet: show what was rendered at another zoom, stretched,
	// until the background render finishes. While zooming nothing new is rendered.
	pDC->FillSolidRect(rcVisible, GetPaperColor());
	pTile = m_bitmapCache.FindNearest(nPage, rcPage.Size(), m_nRotation);
	if (pTile != nullptr)
	{
		const double sx = rcPage.Width() / static_cast<double>(pTile->sizePage.cx);
		const double sy = rcPage.Height() / static_cast<double>(pTile->sizePage.cy);
		const CRect rcDest(
			rcPage.left + static_cast<int>(pTile->rcArea.left * sx), rcPage.top + static_cast<int>(pTile->rcArea.top * sy),
			rcPage.left + static_cast<int>(pTile->rcArea.right * sx), rcPage.top + static_cast<int>(pTile->rcArea.bottom * sy));

		const int nSaved = pDC->SaveDC();
		pDC->IntersectClipRect(rcVisible);
		pDC->SetStretchBltMode(COLORONCOLOR);
		::SelectObject(pTileDC->GetSafeHdc(), pTile->hBitmap);
		pDC->StretchBlt(rcDest.left, rcDest.top, rcDest.Width(), rcDest.Height(),
			pTileDC, 0, 0, pTile->rcArea.Width(), pTile->rcArea.Height(), SRCCOPY);
		pDC->RestoreDC(nSaved);
	}

	if (!m_bZoomAnimating)
		RequestRender(nPage, rcPage, rcVisible);
}

// CRibbonPDFView background rendering

void CRibbonPDFView::RequestRender(int nPage, const CRect& rcPage, const CRect& rcVisible)
{
	if (m_failedPages.count(nPage) != 0)
		return;

	CRect rcLocal = rcVisible;
	rcLocal.OffsetRect(-rcPage.TopLeft());
	auto covers = [&](int nRequestPage, CSize size, int nRotation, const CRect& rcArea)
	{
		CRect rcCommon;
		rcCommon.IntersectRect(rcArea, rcLocal);
		return nRequestPage == nPage && size == rcPage.Size() && nRotation == m_nRotation && rcCommon == rcLocal;
	};

	// Already being rendered or waiting?
	if (m_render.IsActive() && covers(m_render.GetPage(), m_render.GetPageSize(), m_render.GetRotation(), m_render.GetArea()))
		return;
	for (const RenderRequest& request : m_renderQueue)
	{
		if (covers(request.nPage, request.sizePage, request.nRotation, request.rcArea))
			return;
	}

	// Render more than the visible part, so that scrolling a bit further is served from the cache
	CRect rcClient;
	GetClientRect(&rcClient);
	CRect rcArea = rcClient;
	rcArea.OffsetRect(GetScrollPosition());
	rcArea.InflateRect(rcClient.Width() / 4, rcClient.Height() / 2);
	rcArea.IntersectRect(rcArea, rcPage);
	rcArea.UnionRect(rcArea, rcVisible);
	rcArea.OffsetRect(-rcPage.TopLeft());

	// A newer request for the page replaces older ones
	m_renderQueue.erase(std::remove_if(m_renderQueue.begin(), m_renderQueue.end(),
		[nPage](const RenderRequest& request) { return request.nPage == nPage; }), m_renderQueue.end());
	m_renderQueue.push_back(RenderRequest{ nPage, rcPage.Size(), m_nRotation, rcArea });

	if (!m_bRenderTimer)
	{
		SetTimer(kRenderTimer, 1, nullptr);
		m_bRenderTimer = TRUE;
	}
}

BOOL CRibbonPDFView::IsRequestValid(const RenderRequest& request) const
{
	// Still laid out the same way and still near the visible area?
	if (request.nPage >= static_cast<int>(m_pageRects.size()) || request.nRotation != m_nRotation)
		return FALSE;
	const CRect& rcPage = m_pageRects[request.nPage];
	if (rcPage.Size() != request.sizePage)
		return FALSE;

	CRect rcClient;
	GetClientRect(&rcClient);
	CRect rcView = rcClient;
	rcView.OffsetRect(GetScrollPosition());
	rcView.InflateRect(rcClient.Width() / 2, rcClient.Height());
	CRect rcArea = request.rcArea;
	rcArea.OffsetRect(rcPage.TopLeft());
	CRect rcCommon;
	return rcCommon.IntersectRect(rcArea, rcView);
}

void CRibbonPDFView::RenderStep()
{
	if (m_render.IsActive())
	{
		const RenderRequest active = { m_render.GetPage(), m_render.GetPageSize(), m_render.GetRotation(), m_render.GetArea() };
		if (!IsRequestValid(active))
			m_render.Abort();
	}

	// Start the next request; the oldest requests are for the pages painted first
	CRibbonPDFDoc* pDoc = GetDocument();
	while (!m_render.IsActive() && !m_renderQueue.empty())
	{
		const RenderRequest request = m_renderQueue.front();
		if (!IsRequestValid(request))
		{
			m_renderQueue.erase(m_renderQueue.begin());
			continue;
		}
		if (pDoc->IsPageRendering(request.nPage))
			return;     // the navigation pane is rendering this page: try again on the next tick

		m_renderQueue.erase(m_renderQueue.begin());
		if (!m_render.Start(pDoc, request.nPage, request.sizePage, request.nRotation, request.rcArea,
				GetScreenRenderFlags(), theApp.m_bNightMode))
			m_failedPages.insert(request.nPage);
	}

	if (!m_render.IsActive())
	{
		KillTimer(kRenderTimer);
		m_bRenderTimer = FALSE;
		return;
	}

	if (m_render.Continue(kRenderSliceMs))
	{
		const int nPage = m_render.GetPage();
		HBITMAP hBitmap = m_render.DetachBitmap();
		if (hBitmap == nullptr)
		{
			m_failedPages.insert(nPage);
			return;
		}

		const CPageBitmapCache::Tile* pTile = m_bitmapCache.Add(nPage, m_render.GetPageSize(), m_render.GetRotation(),
			m_render.GetArea(), hBitmap);

		// Show it: the rendered area in client coordinates
		CRect rcUpdate = pTile->rcArea;
		rcUpdate.OffsetRect(m_pageRects[nPage].TopLeft() - GetScrollPosition());
		InvalidateRect(rcUpdate, FALSE);
	}
}

void CRibbonPDFView::CancelRendering()
{
	m_render.Abort();
	m_renderQueue.clear();
	m_failedPages.clear();
	if (m_bRenderTimer && GetSafeHwnd() != nullptr)
		KillTimer(kRenderTimer);
	m_bRenderTimer = FALSE;
}

void CRibbonPDFView::OnRenderOptionsChanged()
{
	CancelRendering();
	m_bitmapCache.Clear();
	Invalidate();
}

void CRibbonPDFView::OnViewFastRendering()
{
	theApp.SetFastRendering(!theApp.m_bFastRendering);
	OnRenderOptionsChanged();
}

void CRibbonPDFView::OnUpdateViewFastRendering(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(theApp.m_bFastRendering);
}

void CRibbonPDFView::DrawOverlays(CDC* pDC, int nPage, const CRect& rcPage)
{
	CRibbonPDFDoc* pDoc = GetDocument();

	// Text highlights are ANDed with the page: white turns into the color, dark text stays dark.
	// In night mode the page is dark, so dim colors are ORed instead.
	const BOOL bNight = theApp.m_bNightMode;
	const DWORD dwRop = bNight ? 0x00FA0089 : 0x00A000C9;  // DPo : DPa
	auto highlight = [&](const std::vector<FS_RECTF>& rects, COLORREF clrDay, COLORREF clrNight)
	{
		FPDF_PAGE page = pDoc->GetPage(nPage);
		if (page == nullptr || rects.empty())
			return;
		CBrush brush(bNight ? clrNight : clrDay);
		CBrush* pOldBrush = pDC->SelectObject(&brush);
		for (const FS_RECTF& rc : rects)
		{
			CRect rcScroll = PageRectToScroll(nPage, page, rc);
			rcScroll.IntersectRect(rcScroll, rcPage);
			pDC->PatBlt(rcScroll.left, rcScroll.top, rcScroll.Width(), rcScroll.Height(), dwRop);
		}
		pDC->SelectObject(pOldBrush);
	};

	if (!m_strFind.IsEmpty())
		highlight(GetPageMatches(nPage), RGB(255, 238, 120), RGB(90, 80, 0));

	std::vector<FS_RECTF> rects;
	if (m_matchPos.nPage == nPage)
	{
		GetTextRects(nPage, m_matchPos.nChar, m_nMatchLength, rects);
		highlight(rects, RGB(255, 160, 60), RGB(160, 80, 0));
	}

	int nStart, nCount;
	if (GetSelectionOnPage(nPage, nStart, nCount))
	{
		rects.clear();
		GetTextRects(nPage, nStart, nCount, rects);
		highlight(rects, RGB(160, 205, 255), RGB(0, 70, 140));
	}

	// The selected comment or added text gets a dotted frame; text being dragged shows where it goes
	FS_RECTF rcAnnot;
	if (m_nSelTextPage == nPage && pDoc->GetTextBlockRect(nPage, m_nSelTextId, rcAnnot))
	{
		FPDF_PAGE page = pDoc->GetPage(nPage);
		if (page != nullptr)
		{
			CRect rcFrame = PageRectToScroll(nPage, page, rcAnnot);
			rcFrame.InflateRect(3, 3);
			rcFrame.OffsetRect(m_sizeTextMove);
			CPen pen(PS_DOT, 1, RGB(0, 90, 200));
			CPen* pOldPen = pDC->SelectObject(&pen);
			CBrush* pOldBrush = static_cast<CBrush*>(pDC->SelectStockObject(NULL_BRUSH));
			const int nOldBkMode = pDC->SetBkMode(TRANSPARENT);
			pDC->Rectangle(rcFrame);
			pDC->SetBkMode(nOldBkMode);
			pDC->SelectObject(pOldBrush);
			pDC->SelectObject(pOldPen);
		}
	}
	if (m_nSelAnnotPage == nPage && pDoc->GetAnnotRect(nPage, m_nSelAnnotIndex, rcAnnot))
	{
		FPDF_PAGE page = pDoc->GetPage(nPage);
		if (page != nullptr)
		{
			CRect rcFrame = PageRectToScroll(nPage, page, rcAnnot);
			rcFrame.InflateRect(3, 3);
			CPen pen(PS_DOT, 1, RGB(0, 90, 200));
			CPen* pOldPen = pDC->SelectObject(&pen);
			CBrush* pOldBrush = static_cast<CBrush*>(pDC->SelectStockObject(NULL_BRUSH));
			const int nOldBkMode = pDC->SetBkMode(TRANSPARENT);
			pDC->Rectangle(rcFrame);
			pDC->SetBkMode(nOldBkMode);
			pDC->SelectObject(pOldBrush);
			pDC->SelectObject(pOldPen);
		}
	}
}

// CRibbonPDFView coordinates

BOOL CRibbonPDFView::ScrollToPagePoint(int nPage, CPoint ptScroll, FS_POINTF& pt)
{
	FPDF_PAGE page = GetDocument()->GetPage(nPage);
	if (page == nullptr)
		return FALSE;

	const CRect& rcPage = m_pageRects[nPage];
	double x = 0, y = 0;
	if (!FPDF_DeviceToPage(page, rcPage.left, rcPage.top, rcPage.Width(), rcPage.Height(), m_nRotation,
			ptScroll.x, ptScroll.y, &x, &y))
		return FALSE;

	pt.x = static_cast<float>(x);
	pt.y = static_cast<float>(y);
	return TRUE;
}

CRect CRibbonPDFView::PageRectToScroll(int nPage, FPDF_PAGE page, const FS_RECTF& rc) const
{
	const CRect& rcPage = m_pageRects[nPage];
	int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
	FPDF_PageToDevice(page, rcPage.left, rcPage.top, rcPage.Width(), rcPage.Height(), m_nRotation, rc.left, rc.top, &x1, &y1);
	FPDF_PageToDevice(page, rcPage.left, rcPage.top, rcPage.Width(), rcPage.Height(), m_nRotation, rc.right, rc.bottom, &x2, &y2);
	CRect rcScroll(x1, y1, x2, y2);
	rcScroll.NormalizeRect();
	return rcScroll;
}

// CRibbonPDFView printing

void CRibbonPDFView::OnFilePrintPreview()
{
	// The preview replaces the ribbon with its own; it cannot start from the full screen mode
	CMainFrame* pFrame = DYNAMIC_DOWNCAST(CMainFrame, GetParentFrame());
	if (pFrame != nullptr)
		pFrame->SetFullScreenMode(FALSE);
	AFXPrintPreview(this);
}

void CRibbonPDFView::OnFilePrintCurrent()
{
	m_bPrintCurrentPage = TRUE;
	CView::OnFilePrint();
	m_bPrintCurrentPage = FALSE;
}

void CRibbonPDFView::OnUpdatePrint(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasPages() && GetDocument()->CanPrint());
}

// The print job prints sides of sheets, not document pages: CPrintLayout arranges the
// pages on them. MFC's page numbers 1..n are mapped to sides through m_printSides.
BOOL CRibbonPDFView::OnPreparePrinting(CPrintInfo* pInfo)
{
	CRibbonPDFDoc* pDoc = GetDocument();
	const int nPages = pDoc->GetPageCount();
	if (nPages == 0)
		return FALSE;

	if (m_nManualDuplexPass == 2)
	{
		// The back sides: the same printer, pages and layout as the fronts, without asking again
		pInfo->m_bDirect = TRUE;
		if (!DoPreparePrinting(pInfo))
		{
			m_nManualDuplexPass = 0;
			return FALSE;
		}
	}
	else
	{
		m_nManualDuplexPass = 0;
		CPrintOptions options = theApp.m_printOptions;
		std::vector<int> pages;
		if (pInfo->m_bPreview || pInfo->m_bDirect)
		{
			if (!DoPreparePrinting(pInfo))
				return FALSE;
			for (int i = 0; i < nPages; i++)
				pages.push_back(i);
		}
		else if (!ShowPrintDialog(pInfo, options, pages))
		{
			return FALSE;
		}

		const FS_SIZEF& size = pDoc->GetPageSize(pages.empty() ? 0 : pages.front());
		m_printLayout.Init(options, pages, CSize(static_cast<int>(size.width), static_cast<int>(size.height)));
	}

	// Two-sided printing: by the printer if it can, otherwise the fronts first and then, after
	// the sheets are turned over by hand, the backs
	HDC hdc = pInfo->m_pPD->m_pd.hDC;
	const CRect rcArea(0, 0, ::GetDeviceCaps(hdc, HORZRES), ::GetDeviceCaps(hdc, VERTRES));
	const int nSides = m_printLayout.GetSideCount();
	m_printSides.clear();
	if (pInfo->m_bPreview || !m_printLayout.IsTwoSided())
	{
		// One-sided: the printer's own settings (its "Properties") are left as they are
		for (int i = 0; i < nSides; i++)
			m_printSides.push_back(i);
	}
	else if (m_nManualDuplexPass == 0 && SetPrinterDuplex(pInfo, m_printLayout.GetDuplexMode(rcArea)))
	{
		for (int i = 0; i < nSides; i++)
			m_printSides.push_back(i);
	}
	else
	{
		SetPrinterDuplex(pInfo, DMDUP_SIMPLEX);
		m_nManualDuplexEdge = m_printLayout.GetDuplexMode(rcArea);
		if (m_nManualDuplexPass == 0)
		{
			m_nManualDuplexPass = 1;
			for (int i = 0; i < nSides; i += 2)
				m_printSides.push_back(i);
		}
		else
		{
			// One back for every front; a blank one if the last front has none
			for (int i = 1; i < nSides + 1; i += 2)
				m_printSides.push_back(i < nSides ? i : -1);
			if (m_printLayout.GetOptions().bReverseBacks)
				std::reverse(m_printSides.begin(), m_printSides.end());
		}
	}
	if (m_printSides.empty())
		return FALSE;

	const UINT nCount = static_cast<UINT>(m_printSides.size());
	pInfo->SetMinPage(1);
	pInfo->SetMaxPage(nCount);
	pInfo->m_pPD->m_pd.nFromPage = 1;
	pInfo->m_pPD->m_pd.nToPage = static_cast<WORD>((std::min)(nCount, 0xFFFFu));
	return TRUE;
}

// The Windows print dialog with the "Layout" page. On success pInfo has the printer DC and
// settings, options the layout and pages the document pages to print.
BOOL CRibbonPDFView::ShowPrintDialog(CPrintInfo* pInfo, CPrintOptions& options, std::vector<int>& pages)
{
	const int nPages = GetDocument()->GetPageCount();
	PRINTPAGERANGE ranges[kMaxPageRanges] = {};
	PRINTDLGEX pdx = {};
	pdx.lStructSize = sizeof(pdx);
	pdx.hwndOwner = AfxGetMainWnd()->GetSafeHwnd();
	pdx.Flags = PD_RETURNDC | PD_USEDEVMODECOPIESANDCOLLATE | PD_NOSELECTION
		| (m_bPrintCurrentPage ? PD_CURRENTPAGE : PD_ALLPAGES);
	pdx.nMaxPageRanges = kMaxPageRanges;
	pdx.lpPageRanges = ranges;
	pdx.nMinPage = 1;
	pdx.nMaxPage = static_cast<DWORD>(nPages);
	pdx.nCopies = 1;
	pdx.nStartPage = START_PAGE_GENERAL;

	CPrintOptions edited = options;
	HPROPSHEETPAGE hLayoutPage = CreatePrintLayoutPage(&edited);
	if (hLayoutPage != nullptr)
	{
		pdx.nPropertyPages = 1;
		pdx.lphPropertyPages = &hLayoutPage;
	}

	const HRESULT hr = theApp.DoPrintDialogEx(&pdx);
	if (SUCCEEDED(hr) && pdx.dwResultAction != PD_RESULT_CANCEL)
		theApp.SetPrintOptions(edited);     // "Apply" keeps the settings too
	if (FAILED(hr) || pdx.dwResultAction != PD_RESULT_PRINT || pdx.hDC == nullptr)
	{
		if (pdx.hDC != nullptr)
			::DeleteDC(pdx.hDC);
		return FALSE;
	}
	options = edited;

	// The pages chosen on the "General" page
	pages.clear();
	if ((pdx.Flags & PD_CURRENTPAGE) != 0)
	{
		pages.push_back(m_nCurPage);
	}
	else if ((pdx.Flags & PD_PAGENUMS) != 0)
	{
		for (DWORD i = 0; i < pdx.nPageRanges; i++)
		{
			const int nFrom = (std::max)(1, (std::min)(static_cast<int>(ranges[i].nFromPage), nPages));
			const int nTo = (std::max)(1, (std::min)(static_cast<int>(ranges[i].nToPage), nPages));
			for (int nPage = nFrom; ; nPage += (nTo >= nFrom) ? 1 : -1)
			{
				pages.push_back(nPage - 1);
				if (nPage == nTo)
					break;
			}
		}
	}
	if (pages.empty())
	{
		for (int i = 0; i < nPages; i++)
			pages.push_back(i);
	}

	// What MFC's printing loop needs, as the older print dialog would have left it
	PRINTDLG& pd = pInfo->m_pPD->m_pd;
	pd.hDC = pdx.hDC;
	pd.hDevMode = pdx.hDevMode;
	pd.hDevNames = pdx.hDevNames;
	if ((pdx.Flags & PD_PRINTTOFILE) != 0)
		pd.Flags |= PD_PRINTTOFILE;
	pInfo->m_nNumPreviewPages = AfxGetApp()->m_nNumPreviewPages;
	VERIFY(pInfo->m_strPageDesc.LoadString(AFX_IDS_PREVIEWPAGEDESC));
	return TRUE;
}

// Switches the printer between one- and two-sided printing; FALSE if it cannot print on
// both sides
BOOL CRibbonPDFView::SetPrinterDuplex(CPrintInfo* pInfo, short nDuplex)
{
	const PRINTDLG& pd = pInfo->m_pPD->m_pd;
	if (pd.hDC == nullptr || pd.hDevMode == nullptr || pd.hDevNames == nullptr)
		return nDuplex == DMDUP_SIMPLEX;

	const DEVNAMES* pNames = static_cast<const DEVNAMES*>(::GlobalLock(pd.hDevNames));
	const DEVMODE* pMode = static_cast<const DEVMODE*>(::GlobalLock(pd.hDevMode));
	BOOL bResult = FALSE;
	if (pNames != nullptr && pMode != nullptr)
	{
		LPCTSTR pszDevice = reinterpret_cast<LPCTSTR>(pNames) + pNames->wDeviceOffset;
		LPCTSTR pszPort = reinterpret_cast<LPCTSTR>(pNames) + pNames->wOutputOffset;
		const BOOL bCanDuplex = ::DeviceCapabilities(pszDevice, pszPort, DC_DUPLEX, nullptr, pMode) == 1;
		if (bCanDuplex)
		{
			// A copy: the settings the user picked stay as they are for the next time
			std::vector<BYTE> buffer(pMode->dmSize + pMode->dmDriverExtra);
			memcpy(buffer.data(), pMode, buffer.size());
			DEVMODE* pCopy = reinterpret_cast<DEVMODE*>(buffer.data());
			pCopy->dmFields |= DM_DUPLEX;
			pCopy->dmDuplex = nDuplex;
			bResult = ::ResetDC(pd.hDC, pCopy) != nullptr;
		}
		else
		{
			bResult = nDuplex == DMDUP_SIMPLEX;
		}
	}
	if (pMode != nullptr)
		::GlobalUnlock(pd.hDevMode);
	if (pNames != nullptr)
		::GlobalUnlock(pd.hDevNames);
	return bResult;
}

void CRibbonPDFView::OnBeginPrinting(CDC* /*pDC*/, CPrintInfo* /*pInfo*/)
{
	CancelRendering();
}

void CRibbonPDFView::OnEndPrinting(CDC* pDC, CPrintInfo* pInfo)
{
	CScrollView::OnEndPrinting(pDC, pInfo);

	// The fronts are printed: ask for the sheets to be turned over, then print the backs
	if (!pInfo->m_bPreview && m_nManualDuplexPass == 1 && pInfo->m_nJobNumber != SP_ERROR && pInfo->m_bContinuePrinting)
		PostMessage(WM_PRINT_BACK_SIDES);
	else if (!pInfo->m_bPreview)
		m_nManualDuplexPass = 0;
}

LRESULT CRibbonPDFView::OnPrintBackSides(WPARAM /*wParam*/, LPARAM /*lParam*/)
{
	if (m_nManualDuplexPass != 1)
		return 0;

	CString strMessage;
	VERIFY(strMessage.LoadString(m_nManualDuplexEdge == DMDUP_HORIZONTAL ? IDS_MANUAL_DUPLEX_SHORT : IDS_MANUAL_DUPLEX_LONG));
	if (AfxMessageBox(strMessage, MB_OKCANCEL | MB_ICONINFORMATION) == IDOK && HasPages())
	{
		m_nManualDuplexPass = 2;
		CView::OnFilePrint();
	}
	m_nManualDuplexPass = 0;
	return 0;
}

void CRibbonPDFView::OnPrint(CDC* pDC, CPrintInfo* pInfo)
{
	const int nIndex = static_cast<int>(pInfo->m_nCurPage) - 1;
	if (nIndex < 0 || nIndex >= static_cast<int>(m_printSides.size()) || m_printSides[nIndex] < 0)
		return;     // a blank back side

	std::vector<CPrintCell> cells;
	m_printLayout.GetCells(m_printSides[nIndex], pInfo->m_rectDraw, cells);
	const CPrintOptions& options = m_printLayout.GetOptions();
	const BOOL bFit = options.nLayout != CPrintOptions::kSingle || options.bFit;
	const BOOL bBorders = options.nLayout == CPrintOptions::kMultiple && options.bBorders;
	for (const CPrintCell& cell : cells)
	{
		if (cell.nPage >= 0)
			PrintPageInCell(pDC, pInfo, cell, bFit, bBorders);
	}
}

void CRibbonPDFView::PrintPageInCell(CDC* pDC, CPrintInfo* pInfo, const CPrintCell& cell, BOOL bFit, BOOL bBorder)
{
	CRibbonPDFDoc* pDoc = GetDocument();
	const int nPage = cell.nPage;
	if (nPage < 0 || nPage >= pDoc->GetPageCount())
		return;

	// Printing renders the page at once; a background render of it (thumbnails) has to stop
	pDoc->CancelRenders(nPage);
	FPDF_PAGE page = pDoc->GetPage(nPage);
	if (page == nullptr)
		return;

	// Landscape pages are turned to fit a portrait cell and the other way round, unless the
	// layout says how (booklets)
	const CRect& rcArea = cell.rcCell;
	const FS_SIZEF& size = pDoc->GetPageSize(nPage);
	int nRotation = cell.nRotation;
	if (nRotation < 0)
	{
		const bool bLandscapePage = size.width > size.height;
		const bool bLandscapeCell = rcArea.Width() > rcArea.Height();
		nRotation = (bLandscapePage != bLandscapeCell && size.width != size.height) ? 1 : 0;
	}
	const double dWidth = (nRotation % 2) ? size.height : size.width;     // in points
	const double dHeight = (nRotation % 2) ? size.width : size.height;
	if (dWidth <= 0 || dHeight <= 0 || rcArea.IsRectEmpty())
		return;

	// Fit the page into the cell keeping its proportions, or print it at its real size
	const int nDpiX = pDC->GetDeviceCaps(LOGPIXELSX);
	const int nDpiY = pDC->GetDeviceCaps(LOGPIXELSY);
	int cx, cy;
	if (bFit || nDpiX <= 0 || nDpiY <= 0)
	{
		const double dScale = (std::min)(rcArea.Width() / dWidth, rcArea.Height() / dHeight);
		cx = static_cast<int>(dWidth * dScale);
		cy = static_cast<int>(dHeight * dScale);
	}
	else
	{
		cx = static_cast<int>(dWidth * nDpiX / 72.0 + 0.5);
		cy = static_cast<int>(dHeight * nDpiY / 72.0 + 0.5);
	}
	cx = (std::max)(cx, 1);
	cy = (std::max)(cy, 1);

	// Centered; the two pages of a booklet spread meet at the fold
	int x = rcArea.left + (rcArea.Width() - cx) / 2;
	int y = rcArea.top + (rcArea.Height() - cy) / 2;
	if (cell.nAlign != 0 && nRotation % 2 == 0)
		x = (cell.nAlign > 0) ? rcArea.right - cx : rcArea.left;
	else if (cell.nAlign != 0)
		y = (cell.nAlign > 0) ? rcArea.bottom - cy : rcArea.top;
	const CRect rcDest(CPoint(x, y), CSize(cx, cy));

	if (pInfo->m_bPreview)
	{
		// The preview DC scales printer coordinates down to the screen
		PrintPageAsBitmap(pDC, page, rcDest, nRotation, kPreviewMaxSide, FPDF_ANNOT);
	}
	else if (pDoc->GetFormHandle() != nullptr && FPDF_GetFormType(pDoc->GetHandle()) != FORMTYPE_NONE)
	{
		// Form fields can only be drawn into bitmaps
		const int nMaxSide = MulDiv((std::max)(cx, cy), (std::min)(nDpiX, kMaxPrintDpi), (std::max)(nDpiX, 1));
		PrintPageAsBitmap(pDC, page, rcDest, nRotation, nMaxSide, FPDF_ANNOT | FPDF_PRINTING);
	}
	else
	{
		// Everything else is sent to the printer as vector graphics
		FPDF_RenderPage(pDC->GetSafeHdc(), page, rcDest.left, rcDest.top, rcDest.Width(), rcDest.Height(),
			nRotation, FPDF_ANNOT | FPDF_PRINTING);
	}

	if (bBorder)
	{
		// A thin frame, about 0.2 mm
		CPen pen(PS_SOLID, (std::max)(1, nDpiX / 120), RGB(0, 0, 0));
		CPen* pOldPen = pDC->SelectObject(&pen);
		CBrush* pOldBrush = static_cast<CBrush*>(pDC->SelectStockObject(NULL_BRUSH));
		pDC->Rectangle(rcDest);
		pDC->SelectObject(pOldBrush);
		pDC->SelectObject(pOldPen);
	}
}

void CRibbonPDFView::PrintPageAsBitmap(CDC* pDC, FPDF_PAGE page, const CRect& rcDest, int nRotation, int nMaxSide, int nFlags)
{
	const double dScale = (std::min)(1.0, static_cast<double>(nMaxSide) / (std::max)(rcDest.Width(), rcDest.Height()));
	const int cxBitmap = (std::max)(1, static_cast<int>(rcDest.Width() * dScale));
	const int cyBitmap = (std::max)(1, static_cast<int>(rcDest.Height() * dScale));
	FPDF_FORMHANDLE hForm = GetDocument()->GetFormHandle();

	pDC->SetStretchBltMode(HALFTONE);
	pDC->SetBrushOrg(0, 0);

	// Render in horizontal bands to keep memory use low at printer resolutions
	for (int y = 0; y < cyBitmap; y += kPrintBandHeight)
	{
		const int cyBand = (std::min)(kPrintBandHeight, cyBitmap - y);
		ScopedFPDFBitmap bitmap(FPDFBitmap_Create(cxBitmap, cyBand, 0));
		if (!bitmap)
			return;

		FPDFBitmap_FillRect(bitmap.get(), 0, 0, cxBitmap, cyBand, 0xFFFFFFFF);
		FPDF_RenderPageBitmap(bitmap.get(), page, 0, -y, cxBitmap, cyBitmap, nRotation, nFlags);
		if (hForm != nullptr)
			FPDF_FFLDraw(hForm, bitmap.get(), page, 0, -y, cxBitmap, cyBitmap, nRotation, nFlags);

		const int yTop = rcDest.top + MulDiv(y, rcDest.Height(), cyBitmap);
		const int yBottom = rcDest.top + MulDiv(y + cyBand, rcDest.Height(), cyBitmap);
		BlitBitmap(pDC, bitmap.get(), CRect(rcDest.left, yTop, rcDest.right, yBottom));
	}
}

// CRibbonPDFView message handlers

void CRibbonPDFView::OnRButtonUp(UINT /* nFlags */, CPoint point)
{
	ClientToScreen(&point);
	OnContextMenu(this, point);
}

void CRibbonPDFView::OnContextMenu(CWnd* /* pWnd */, CPoint point)
{
	theApp.GetContextMenuManager()->ShowPopupMenu(IDR_POPUP_EDIT, point.x, point.y, this, TRUE);
}

BOOL CRibbonPDFView::OnEraseBkgnd(CDC* /*pDC*/)
{
	return TRUE;    // OnDraw paints the whole area
}

void CRibbonPDFView::OnSize(UINT nType, int cx, int cy)
{
	CScrollView::OnSize(nType, cx, cy);

	if (m_bInLayout || cx <= 0 || cy <= 0)
		return;

	// Keep the content at the top of the window in place
	StopAnimations();
	const ViewAnchor anchor = GetAnchor(CPoint(cx / 2, 0));
	RecalcLayout();
	RestoreAnchor(anchor);
	UpdateCurrentPage();
	UpdateStatusBar();
}

void CRibbonPDFView::OnTimer(UINT_PTR nIDEvent)
{
	switch (nIDEvent)
	{
	case kAnimationTimer:
		AnimationStep();
		break;
	case kRenderTimer:
		RenderStep();
		break;
	case kSearchTimer:
		SearchStep();
		break;
	default:
		CScrollView::OnTimer(nIDEvent);
		break;
	}
}

BOOL CRibbonPDFView::OnScrollBy(CSize sizeScroll, BOOL bDoScroll)
{
	// Scrolling with the scroll bar takes over from a smooth scroll in progress
	if (bDoScroll)
		m_bScrollAnimating = FALSE;

	const BOOL bResult = CScrollView::OnScrollBy(sizeScroll, bDoScroll);
	if (bResult && bDoScroll)
	{
		UpdateCurrentPage();
		UpdateStatusBar();
	}
	return bResult;
}

void CRibbonPDFView::OnKeyDown(UINT nChar, UINT nRepCnt, UINT nFlags)
{
	CRect rcClient;
	GetClientRect(&rcClient);
	const int nPageStep = (std::max)(rcClient.Height() - kLineStep, kLineStep);

	// The low byte of the scroll code is for the horizontal bar, the high byte for the vertical one
	switch (nChar)
	{
	case VK_UP:
		SmoothScrollBy(-kLineStep);
		break;
	case VK_DOWN:
		SmoothScrollBy(kLineStep);
		break;
	case VK_LEFT:
		OnScroll(MAKEWORD(SB_LINELEFT, 0xFF), 0);
		break;
	case VK_RIGHT:
		OnScroll(MAKEWORD(SB_LINERIGHT, 0xFF), 0);
		break;
	case VK_PRIOR:
		SmoothScrollBy(-nPageStep);
		break;
	case VK_NEXT:
	case VK_SPACE:
		SmoothScrollBy(nPageStep);
		break;
	case VK_HOME:
		GoToPage(0);
		break;
	case VK_END:
		GoToPage(static_cast<int>(m_pageRects.size()) - 1);
		break;
	case VK_DELETE:
		OnAnnotDelete();
		break;
	case VK_ESCAPE:
		// Cancel a running search; otherwise leave the note mode and drop the selection
		// and search highlights
		if (m_bSearching)
		{
			StopSearch();
			break;
		}
		if (CMainFrame* pFrame = DYNAMIC_DOWNCAST(CMainFrame, GetParentFrame()))
		{
			if (pFrame->IsFullScreenMode())
			{
				pFrame->SetFullScreenMode(FALSE);
				break;
			}
		}
		m_bNoteMode = m_bTextMode = FALSE;
		ClearSelection();
		SelectAnnot(-1, -1);
		SelectTextBlock(-1, -1);
		m_strFind.Empty();
		ResetSearch();
		Invalidate();
		break;
	default:
		CScrollView::OnKeyDown(nChar, nRepCnt, nFlags);
		break;
	}
}

BOOL CRibbonPDFView::OnMouseWheel(UINT nFlags, short zDelta, CPoint pt)
{
	if (!HasPages())
		return TRUE;

	if ((nFlags & MK_CONTROL) != 0)
	{
		// Ctrl+wheel zooms around the mouse pointer; touchpads send fractions of a notch
		ScreenToClient(&pt);
		const double dBase = m_bZoomAnimating ? m_dZoomTarget : m_dZoom;
		AnimateZoomTo(dBase * std::pow(kWheelZoomFactor, zDelta / static_cast<double>(WHEEL_DELTA)), pt);
		return TRUE;
	}

	// Shift+wheel scrolls sideways; turning the wheel up goes left
	if ((nFlags & MK_SHIFT) != 0)
	{
		ScrollHorizontally(-zDelta);
		return TRUE;
	}

	if (!SmoothScrollingEnabled())
	{
		if (FlipPageAtEdge(zDelta < 0 ? 1 : -1))
			return TRUE;
		return CScrollView::OnMouseWheel(nFlags, zDelta, pt);
	}

	UINT nLines = 3;
	::SystemParametersInfo(SPI_GETWHEELSCROLLLINES, 0, &nLines, 0);
	CRect rcClient;
	GetClientRect(&rcClient);
	const double dStep = (nLines == WHEEL_PAGESCROLL) ? rcClient.Height() - kLineStep : static_cast<double>(nLines) * kLineStep;
	SmoothScrollBy(-zDelta * dStep / WHEEL_DELTA);
	return TRUE;
}

LRESULT CRibbonPDFView::OnMouseHWheel(WPARAM wParam, LPARAM /*lParam*/)
{
	// Tilting the wheel or swiping a touchpad sideways; positive values go right
	ScrollHorizontally(GET_WHEEL_DELTA_WPARAM(wParam));
	return 0;
}

void CRibbonPDFView::OnFirstPage()
{
	GoToPage(0);
}

// In the two page layout these go a whole row (two pages) at a time
void CRibbonPDFView::OnPrevPage()
{
	GoToPage(GetRowStart(m_nCurPage) - GetPagesPerRow());
}

void CRibbonPDFView::OnNextPage()
{
	GoToPage(GetRowStart(m_nCurPage) + GetPagesPerRow());
}

void CRibbonPDFView::OnLastPage()
{
	GoToPage(static_cast<int>(m_pageRects.size()) - 1);
}

void CRibbonPDFView::OnUpdateFirstPrevPage(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasPages() && GetRowStart(m_nCurPage) > 0);
}

void CRibbonPDFView::OnUpdateNextLastPage(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasPages() && GetRowStart(m_nCurPage) + GetPagesPerRow() < static_cast<int>(m_pageRects.size()));
}

void CRibbonPDFView::OnViewPageLayout(UINT nID)
{
	switch (nID)
	{
	case ID_VIEW_SINGLE_PAGE:
		SetPageLayout(CRibbonPDFApp::kSinglePage);
		break;
	case ID_VIEW_TWO_PAGES:
		SetPageLayout(CRibbonPDFApp::kTwoPages);
		break;
	default:
		SetPageLayout(CRibbonPDFApp::kContinuous);
		break;
	}
}

void CRibbonPDFView::OnUpdateViewPageLayout(CCmdUI* pCmdUI)
{
	int nLayout = CRibbonPDFApp::kContinuous;
	if (pCmdUI->m_nID == ID_VIEW_SINGLE_PAGE)
		nLayout = CRibbonPDFApp::kSinglePage;
	else if (pCmdUI->m_nID == ID_VIEW_TWO_PAGES)
		nLayout = CRibbonPDFApp::kTwoPages;
	pCmdUI->SetRadio(theApp.m_nPageLayout == nLayout);
}

void CRibbonPDFView::OnZoomIn()
{
	AnimateZoomTo(GetZoomStep(TRUE), GetClientCenter());
}

void CRibbonPDFView::OnZoomOut()
{
	AnimateZoomTo(GetZoomStep(FALSE), GetClientCenter());
}

void CRibbonPDFView::OnZoomActual()
{
	AnimateZoomTo(1.0, GetClientCenter());
}

void CRibbonPDFView::OnFitWidth()
{
	SetZoom(m_dZoom, ZoomMode::FitWidth, GetClientCenter());
}

void CRibbonPDFView::OnFitPage()
{
	SetZoom(m_dZoom, ZoomMode::FitPage, GetClientCenter());
}

void CRibbonPDFView::OnUpdateZoomIn(CCmdUI* pCmdUI)
{
	const double dZoom = m_bZoomAnimating ? m_dZoomTarget : m_dZoom;
	pCmdUI->Enable(HasPages() && dZoom < kMaxZoom * 0.999);
}

void CRibbonPDFView::OnUpdateZoomOut(CCmdUI* pCmdUI)
{
	const double dZoom = m_bZoomAnimating ? m_dZoomTarget : m_dZoom;
	pCmdUI->Enable(HasPages() && dZoom > kMinZoom * 1.001);
}

void CRibbonPDFView::OnUpdateFitWidth(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasPages());
	pCmdUI->SetCheck(HasPages() && m_zoomMode == ZoomMode::FitWidth);
}

void CRibbonPDFView::OnUpdateFitPage(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasPages());
	pCmdUI->SetCheck(HasPages() && m_zoomMode == ZoomMode::FitPage);
}

void CRibbonPDFView::OnRotateLeft()
{
	Rotate(-1);
}

void CRibbonPDFView::OnRotateRight()
{
	Rotate(1);
}

void CRibbonPDFView::OnUpdateHasPages(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasPages());
}


// CRibbonPDFView diagnostics

#ifdef _DEBUG
void CRibbonPDFView::AssertValid() const
{
	CScrollView::AssertValid();
}

void CRibbonPDFView::Dump(CDumpContext& dc) const
{
	CScrollView::Dump(dc);
}

CRibbonPDFDoc* CRibbonPDFView::GetDocument() const // non-debug version is inline
{
	ASSERT(m_pDocument->IsKindOf(RUNTIME_CLASS(CRibbonPDFDoc)));
	return (CRibbonPDFDoc*)m_pDocument;
}
#endif //_DEBUG
