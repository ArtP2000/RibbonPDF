// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// NavigationPane.cpp : the docking pane with page thumbnails and bookmarks
//

#include "pch.h"
#include "framework.h"
#include "RibbonPDF.h"
#include "RibbonPDFDoc.h"
#include "RibbonPDFView.h"
#include "NavigationPane.h"

#include <fpdf_doc.h>

#include <algorithm>
#include <uxtheme.h>

#pragma comment(lib, "uxtheme.lib")

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

namespace
{
	const int kPadding = 10;            // around the thumbnails
	const int kMaxThumbWidth = 150;
	const int kLabelHeight = 20;        // page number below a thumbnail
	const int kItemGap = 10;
	const int kWheelStep = 60;
	const int kLineStep = 20;
	const size_t kMaxBitmaps = 120;
	const UINT_PTR kRenderTimer = 1;
	const int kRenderSliceMs = 20;      // rendering time per timer tick

	const COLORREF kCurrentFill = RGB(204, 228, 247);
	const COLORREF kCurrentBorder = RGB(125, 175, 225);

	CRibbonPDFView* GetActivePdfView()
	{
		CFrameWnd* pFrame = DYNAMIC_DOWNCAST(CFrameWnd, AfxGetMainWnd());
		return pFrame ? DYNAMIC_DOWNCAST(CRibbonPDFView, pFrame->GetActiveView()) : nullptr;
	}
}


// CThumbnailsWnd

CThumbnailsWnd::CThumbnailsWnd()
	: m_pDoc(nullptr)
	, m_nPages(0)
	, m_nCurPage(-1)
	, m_nScrollPos(0)
	, m_nTotalHeight(0)
	, m_bTimerActive(FALSE)
{
}

CThumbnailsWnd::~CThumbnailsWnd()
{
	ClearBitmaps();
}

BEGIN_MESSAGE_MAP(CThumbnailsWnd, CWnd)
	ON_WM_PAINT()
	ON_WM_ERASEBKGND()
	ON_WM_SIZE()
	ON_WM_VSCROLL()
	ON_WM_MOUSEWHEEL()
	ON_WM_LBUTTONDOWN()
	ON_WM_SETCURSOR()
	ON_WM_TIMER()
	ON_WM_DESTROY()
END_MESSAGE_MAP()

BOOL CThumbnailsWnd::Create(CWnd* pParent, UINT nID)
{
	const CString strClass = AfxRegisterWndClass(CS_DBLCLKS, ::LoadCursor(nullptr, IDC_ARROW));
	return CWnd::Create(strClass, nullptr, WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPSIBLINGS, CRect(0, 0, 0, 0), pParent, nID);
}

void CThumbnailsWnd::SetDocument(CRibbonPDFDoc* pDoc)
{
	ClearBitmaps();
	m_pDoc = pDoc;
	m_nPages = (pDoc != nullptr) ? pDoc->GetPageCount() : 0;
	m_nCurPage = -1;
	m_nScrollPos = 0;
	RecalcLayout();
	Invalidate();
}

BOOL CThumbnailsWnd::HasDocument() const
{
	// The document may already hold another file while this window has not been told yet
	return m_pDoc != nullptr && m_nPages > 0 && m_pDoc->GetPageCount() == m_nPages;
}

void CThumbnailsWnd::InvalidateAll()
{
	ClearBitmaps();
	Invalidate();
}

void CThumbnailsWnd::ClearBitmaps()
{
	m_render.Abort();
	for (auto& item : m_bitmaps)
		::DeleteObject(item.second);
	m_bitmaps.clear();
}

void CThumbnailsWnd::RecalcLayout()
{
	m_thumbRects.clear();
	m_nTotalHeight = 0;
	if (GetSafeHwnd() == nullptr)
		return;

	CRect rcClient;
	GetClientRect(&rcClient);
	const int cxBox = (std::min)(rcClient.Width() - 2 * kPadding, kMaxThumbWidth);
	if (!HasDocument() || cxBox <= 10)
	{
		UpdateScrollBar();
		return;
	}

	// Each thumbnail fits a box of cxBox x (1.5 * cxBox), keeping the page proportions
	const int cyBoxMax = cxBox * 3 / 2;
	int y = kPadding;
	m_thumbRects.resize(m_nPages);
	for (int i = 0; i < m_nPages; i++)
	{
		const FS_SIZEF& size = m_pDoc->GetPageSize(i);
		int cx = cxBox;
		int cy = static_cast<int>(cxBox * size.height / size.width);
		if (cy > cyBoxMax)
		{
			cy = cyBoxMax;
			cx = (std::max)(1, static_cast<int>(cyBoxMax * size.width / size.height));
		}
		cy = (std::max)(cy, 1);
		m_thumbRects[i] = CRect(CPoint((rcClient.Width() - cx) / 2, y), CSize(cx, cy));
		y += cy + kLabelHeight + kItemGap;
	}
	m_nTotalHeight = y - kItemGap + kPadding;
	UpdateScrollBar();
}

void CThumbnailsWnd::UpdateScrollBar()
{
	CRect rcClient;
	GetClientRect(&rcClient);
	m_nScrollPos = (std::max)(0, (std::min)(m_nScrollPos, m_nTotalHeight - rcClient.Height()));

	SCROLLINFO si = { sizeof(SCROLLINFO) };
	si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
	si.nMin = 0;
	si.nMax = (std::max)(m_nTotalHeight - 1, 0);
	si.nPage = rcClient.Height();
	si.nPos = m_nScrollPos;
	SetScrollInfo(SB_VERT, &si, TRUE);
}

void CThumbnailsWnd::ScrollTo(int nPos)
{
	CRect rcClient;
	GetClientRect(&rcClient);
	nPos = (std::max)(0, (std::min)(nPos, m_nTotalHeight - rcClient.Height()));
	if (nPos == m_nScrollPos)
		return;

	ScrollWindow(0, m_nScrollPos - nPos);
	m_nScrollPos = nPos;
	SetScrollPos(SB_VERT, nPos);
	UpdateWindow();
}

CRect CThumbnailsWnd::GetItemRect(int nPage) const
{
	CRect rc = m_thumbRects[nPage];
	rc.bottom += kLabelHeight;
	rc.InflateRect(4, 4);
	rc.OffsetRect(0, -m_nScrollPos);
	return rc;
}

void CThumbnailsWnd::GetVisibleRange(int& nFirst, int& nLast) const
{
	CRect rcClient;
	GetClientRect(&rcClient);
	const int yTop = m_nScrollPos;
	const int yBottom = m_nScrollPos + rcClient.Height();

	auto it = std::lower_bound(m_thumbRects.begin(), m_thumbRects.end(), yTop,
		[](const CRect& rc, int y) { return rc.bottom + kLabelHeight < y; });
	nFirst = (std::min)(static_cast<int>(it - m_thumbRects.begin()), static_cast<int>(m_thumbRects.size()) - 1);
	nLast = nFirst;
	while (nLast + 1 < static_cast<int>(m_thumbRects.size()) && m_thumbRects[nLast + 1].top < yBottom)
		nLast++;
}

int CThumbnailsWnd::HitTest(CPoint point) const
{
	if (m_thumbRects.empty())
		return -1;

	// Called on every mouse move: only the visible thumbnails are checked
	int nFirst, nLast;
	GetVisibleRange(nFirst, nLast);
	for (int i = nFirst; i <= nLast; i++)
	{
		if (GetItemRect(i).PtInRect(point))
			return i;
	}
	return -1;
}

void CThumbnailsWnd::SetCurrentPage(int nPage)
{
	if (nPage == m_nCurPage || !HasDocument() || m_thumbRects.empty())
		return;

	if (m_nCurPage >= 0 && m_nCurPage < m_nPages)
		InvalidateRect(GetItemRect(m_nCurPage));
	m_nCurPage = nPage;
	if (nPage < 0 || nPage >= m_nPages)
		return;
	InvalidateRect(GetItemRect(nPage));

	// Keep the current page visible
	CRect rcClient;
	GetClientRect(&rcClient);
	const CRect rcItem = GetItemRect(nPage);
	if (rcItem.top < rcClient.top)
		ScrollTo(m_nScrollPos + rcItem.top - kPadding);
	else if (rcItem.bottom > rcClient.bottom)
		ScrollTo(m_nScrollPos + rcItem.bottom - rcClient.bottom + kPadding);
}

void CThumbnailsWnd::InvalidatePage(int nPage)
{
	if (m_render.IsActive() && m_render.GetPage() == nPage)
		m_render.Abort();
	auto it = m_bitmaps.find(nPage);
	if (it != m_bitmaps.end())
	{
		::DeleteObject(it->second);
		m_bitmaps.erase(it);
	}
	if (nPage >= 0 && nPage < static_cast<int>(m_thumbRects.size()))
		InvalidateRect(GetItemRect(nPage));
}

void CThumbnailsWnd::StartTimer()
{
	if (!m_bTimerActive)
	{
		SetTimer(kRenderTimer, 1, nullptr);
		m_bTimerActive = TRUE;
	}
}

void CThumbnailsWnd::RenderStep()
{
	int nFirst = 0, nLast = -1;
	if (HasDocument() && !m_thumbRects.empty())
		GetVisibleRange(nFirst, nLast);

	// A thumbnail scrolled out of view is not worth finishing
	if (m_render.IsActive() && (m_render.GetPage() < nFirst || m_render.GetPage() > nLast))
		m_render.Abort();

	// Start the first visible thumbnail that is missing; pages the main view is rendering
	// right now are left for later
	for (int i = nFirst; i <= nLast && !m_render.IsActive(); i++)
	{
		if (m_bitmaps.count(i) != 0 || m_pDoc->IsPageRendering(i))
			continue;
		const CSize size = m_thumbRects[i].Size();
		if (!m_render.Start(m_pDoc, i, size, 0, CRect(CPoint(0, 0), size), FPDF_ANNOT, theApp.m_bNightMode))
			m_bitmaps[i] = nullptr;     // do not retry a page that fails to load
	}

	if (!m_render.IsActive())
	{
		// Done, unless some pages were busy: then try again on the next tick
		BOOL bWaiting = FALSE;
		for (int i = nFirst; i <= nLast; i++)
			bWaiting |= m_bitmaps.count(i) == 0;
		if (!bWaiting)
		{
			KillTimer(kRenderTimer);
			m_bTimerActive = FALSE;
		}
		return;
	}

	if (!m_render.Continue(kRenderSliceMs))
		return;

	const int nPage = m_render.GetPage();
	m_bitmaps[nPage] = m_render.DetachBitmap();     // nullptr if rendering failed
	InvalidateRect(GetItemRect(nPage), FALSE);

	// Drop thumbnails far away from the visible ones
	for (auto it = m_bitmaps.begin(); m_bitmaps.size() > kMaxBitmaps && it != m_bitmaps.end();)
	{
		if (it->first < nFirst - static_cast<int>(kMaxBitmaps) / 2 || it->first > nLast + static_cast<int>(kMaxBitmaps) / 2)
		{
			::DeleteObject(it->second);
			it = m_bitmaps.erase(it);
		}
		else
		{
			++it;
		}
	}
}

void CThumbnailsWnd::OnPaint()
{
	CPaintDC dc(this);
	CRect rcClient;
	GetClientRect(&rcClient);

	CDC dcBuffer;
	CBitmap bmBuffer;
	if (!dcBuffer.CreateCompatibleDC(&dc)
		|| !bmBuffer.CreateCompatibleBitmap(&dc, (std::max)(rcClient.Width(), 1), (std::max)(rcClient.Height(), 1)))
		return;     // out of GDI resources
	CBitmap* pOldBuffer = dcBuffer.SelectObject(&bmBuffer);
	dcBuffer.FillSolidRect(rcClient, ::GetSysColor(COLOR_WINDOW));

	BOOL bMissing = FALSE;
	if (HasDocument() && !m_thumbRects.empty())
	{
		CDC dcThumb;
		dcThumb.CreateCompatibleDC(&dc);
		HGDIOBJ hOldThumb = dcThumb.GetCurrentBitmap()->GetSafeHandle();
		CFont* pOldFont = dcBuffer.SelectObject(&afxGlobalData.fontRegular);
		dcBuffer.SetBkMode(TRANSPARENT);
		dcBuffer.SetTextColor(::GetSysColor(COLOR_WINDOWTEXT));

		int nFirst, nLast;
		GetVisibleRange(nFirst, nLast);
		for (int i = nFirst; i <= nLast; i++)
		{
			if (i == m_nCurPage)
			{
				const CRect rcItem = GetItemRect(i);
				dcBuffer.FillSolidRect(rcItem, kCurrentBorder);
				dcBuffer.FillSolidRect(rcItem.left + 1, rcItem.top + 1, rcItem.Width() - 2, rcItem.Height() - 2, kCurrentFill);
			}

			CRect rcThumb = m_thumbRects[i];
			rcThumb.OffsetRect(0, -m_nScrollPos);
			dcBuffer.FillSolidRect(rcThumb.left + 2, rcThumb.top + 2, rcThumb.Width(), rcThumb.Height(), RGB(200, 200, 200));
			dcBuffer.FillSolidRect(rcThumb.left - 1, rcThumb.top - 1, rcThumb.Width() + 2, rcThumb.Height() + 2, RGB(150, 150, 150));

			auto it = m_bitmaps.find(i);
			if (it != m_bitmaps.end() && it->second != nullptr)
			{
				::SelectObject(dcThumb.GetSafeHdc(), it->second);
				dcBuffer.BitBlt(rcThumb.left, rcThumb.top, rcThumb.Width(), rcThumb.Height(), &dcThumb, 0, 0, SRCCOPY);
			}
			else
			{
				// No entry: not rendered yet; a null entry: the page failed to load
				dcBuffer.FillSolidRect(rcThumb, theApp.m_bNightMode ? kNightPaper : RGB(255, 255, 255));
				if (it == m_bitmaps.end())
					bMissing = TRUE;
			}

			// The page's own label if it has one ("iv"), otherwise its number
			CString strLabel = m_pDoc->GetPageLabel(i);
			if (strLabel.IsEmpty())
				strLabel.Format(_T("%d"), i + 1);
			CRect rcLabel(rcThumb.left - 20, rcThumb.bottom, rcThumb.right + 20, rcThumb.bottom + kLabelHeight);
			dcBuffer.DrawText(strLabel, rcLabel, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
		}

		dcBuffer.SelectObject(pOldFont);
		::SelectObject(dcThumb.GetSafeHdc(), hOldThumb);
	}

	dc.BitBlt(0, 0, rcClient.Width(), rcClient.Height(), &dcBuffer, 0, 0, SRCCOPY);
	dcBuffer.SelectObject(pOldBuffer);

	// Missing thumbnails are rendered in the background, keeping the window responsive
	if (bMissing)
		StartTimer();
}

void CThumbnailsWnd::OnTimer(UINT_PTR nIDEvent)
{
	if (nIDEvent == kRenderTimer)
		RenderStep();
	else
		CWnd::OnTimer(nIDEvent);
}

BOOL CThumbnailsWnd::OnEraseBkgnd(CDC* /*pDC*/)
{
	return TRUE;
}

void CThumbnailsWnd::OnSize(UINT nType, int cx, int cy)
{
	CWnd::OnSize(nType, cx, cy);

	// The thumbnail size depends on the width
	const int nOldWidth = m_thumbRects.empty() ? -1 : m_thumbRects.front().Width();
	RecalcLayout();
	if (m_thumbRects.empty() || m_thumbRects.front().Width() != nOldWidth)
		ClearBitmaps();
	Invalidate();
}

void CThumbnailsWnd::OnVScroll(UINT nSBCode, UINT /*nPos*/, CScrollBar* /*pScrollBar*/)
{
	CRect rcClient;
	GetClientRect(&rcClient);
	SCROLLINFO si = { sizeof(SCROLLINFO), SIF_ALL };
	GetScrollInfo(SB_VERT, &si);

	int nPos = m_nScrollPos;
	switch (nSBCode)
	{
	case SB_LINEUP:
		nPos -= kLineStep;
		break;
	case SB_LINEDOWN:
		nPos += kLineStep;
		break;
	case SB_PAGEUP:
		nPos -= rcClient.Height();
		break;
	case SB_PAGEDOWN:
		nPos += rcClient.Height();
		break;
	case SB_THUMBTRACK:
	case SB_THUMBPOSITION:
		nPos = si.nTrackPos;
		break;
	case SB_TOP:
		nPos = 0;
		break;
	case SB_BOTTOM:
		nPos = m_nTotalHeight;
		break;
	}
	ScrollTo(nPos);
}

BOOL CThumbnailsWnd::OnMouseWheel(UINT /*nFlags*/, short zDelta, CPoint /*pt*/)
{
	ScrollTo(m_nScrollPos - zDelta * kWheelStep / WHEEL_DELTA);
	return TRUE;
}

void CThumbnailsWnd::OnLButtonDown(UINT nFlags, CPoint point)
{
	CWnd::OnLButtonDown(nFlags, point);
	SetFocus();

	const int nPage = HitTest(point);
	CRibbonPDFView* pView = GetActivePdfView();
	if (nPage >= 0 && pView != nullptr && HasDocument())
		pView->GoToPage(nPage);
}

BOOL CThumbnailsWnd::OnSetCursor(CWnd* pWnd, UINT nHitTest, UINT message)
{
	if (nHitTest == HTCLIENT)
	{
		CPoint point;
		::GetCursorPos(&point);
		ScreenToClient(&point);
		if (HitTest(point) >= 0)
		{
			::SetCursor(::LoadCursor(nullptr, IDC_HAND));
			return TRUE;
		}
	}
	return CWnd::OnSetCursor(pWnd, nHitTest, message);
}

void CThumbnailsWnd::OnDestroy()
{
	if (m_bTimerActive)
		KillTimer(kRenderTimer);
	m_bTimerActive = FALSE;
	ClearBitmaps();
	CWnd::OnDestroy();
}


// CBookmarksTree

CBookmarksTree::CBookmarksTree()
	: m_pDoc(nullptr)
	, m_nItems(0)
	, m_bSelectedByClick(FALSE)
{
}

BEGIN_MESSAGE_MAP(CBookmarksTree, CTreeCtrl)
	ON_NOTIFY_REFLECT(TVN_SELCHANGED, &CBookmarksTree::OnSelChanged)
	ON_NOTIFY_REFLECT(NM_CLICK, &CBookmarksTree::OnClick)
END_MESSAGE_MAP()

void CBookmarksTree::Load(CRibbonPDFDoc* pDoc)
{
	SetRedraw(FALSE);
	DeleteAllItems();
	m_pDoc = pDoc;
	m_nItems = 0;

	if (pDoc != nullptr && pDoc->IsLoaded())
	{
		std::set<FPDF_BOOKMARK> visited;
		AddChildren(nullptr, TVI_ROOT, 0, visited);
	}
	if (m_nItems == 0)
	{
		CString strEmpty;
		VERIFY(strEmpty.LoadString(IDS_NO_BOOKMARKS));
		InsertItem(strEmpty);
	}

	SetRedraw(TRUE);
	Invalidate();
}

void CBookmarksTree::AddChildren(FPDF_BOOKMARK parent, HTREEITEM hParent, int nDepth, std::set<FPDF_BOOKMARK>& visited)
{
	// Damaged outlines can contain loops, so stop at items already seen
	FPDF_DOCUMENT doc = m_pDoc->GetHandle();
	for (FPDF_BOOKMARK bookmark = FPDFBookmark_GetFirstChild(doc, parent);
		bookmark != nullptr && visited.insert(bookmark).second && m_nItems < 20000;
		bookmark = FPDFBookmark_GetNextSibling(doc, bookmark))
	{
		CString strTitle;
		const unsigned long cbTitle = FPDFBookmark_GetTitle(bookmark, nullptr, 0);
		if (cbTitle > sizeof(WCHAR))
		{
			const int cchTitle = static_cast<int>(cbTitle / sizeof(WCHAR));
			FPDFBookmark_GetTitle(bookmark, strTitle.GetBuffer(cchTitle), cbTitle);
			strTitle.ReleaseBuffer(cchTitle - 1);
		}

		HTREEITEM hItem = InsertItem(strTitle, hParent);
		SetItemData(hItem, reinterpret_cast<DWORD_PTR>(bookmark));
		m_nItems++;

		if (nDepth < 64)
			AddChildren(bookmark, hItem, nDepth + 1, visited);

		// A positive count means the item is initially open
		if (FPDFBookmark_GetCount(bookmark) > 0)
			Expand(hItem, TVE_EXPAND);
	}
}

void CBookmarksTree::Activate(HTREEITEM hItem)
{
	FPDF_BOOKMARK bookmark = hItem ? reinterpret_cast<FPDF_BOOKMARK>(GetItemData(hItem)) : nullptr;
	CRibbonPDFView* pView = GetActivePdfView();
	if (bookmark == nullptr || pView == nullptr || m_pDoc == nullptr || !m_pDoc->IsLoaded())
		return;

	FPDF_DEST dest = FPDFBookmark_GetDest(m_pDoc->GetHandle(), bookmark);
	if (dest != nullptr)
		pView->GoToDest(dest);
	else if (FPDF_ACTION action = FPDFBookmark_GetAction(bookmark))
		pView->ExecuteAction(action);
}

void CBookmarksTree::OnSelChanged(NMHDR* pNMHDR, LRESULT* pResult)
{
	const NMTREEVIEW* pTree = reinterpret_cast<NMTREEVIEW*>(pNMHDR);
	if (pTree->action != TVC_UNKNOWN)   // changed by the user, not by the program
	{
		m_bSelectedByClick = (pTree->action == TVC_BYMOUSE);
		Activate(pTree->itemNew.hItem);
	}
	*pResult = 0;
}

void CBookmarksTree::OnClick(NMHDR* /*pNMHDR*/, LRESULT* pResult)
{
	// Clicking the already selected item goes to it again
	if (m_bSelectedByClick)
	{
		m_bSelectedByClick = FALSE;
	}
	else
	{
		CPoint point;
		::GetCursorPos(&point);
		ScreenToClient(&point);
		UINT nFlags = 0;
		HTREEITEM hItem = HitTest(point, &nFlags);
		if (hItem != nullptr && hItem == GetSelectedItem() && (nFlags & TVHT_ONITEM))
			Activate(hItem);
	}
	*pResult = 0;
}


// CNavigationPane

BEGIN_MESSAGE_MAP(CNavigationPane, CDockablePane)
	ON_WM_CREATE()
	ON_WM_SIZE()
END_MESSAGE_MAP()

int CNavigationPane::OnCreate(LPCREATESTRUCT lpCreateStruct)
{
	if (CDockablePane::OnCreate(lpCreateStruct) == -1)
		return -1;

	CRect rectDummy(0, 0, 0, 0);
	if (!m_wndTabs.Create(CMFCTabCtrl::STYLE_3D_ROUNDED, rectDummy, this, 1, CMFCTabCtrl::LOCATION_TOP))
		return -1;

	if (!m_wndThumbnails.Create(&m_wndTabs, 2))
		return -1;

	const DWORD dwTreeStyle = WS_CHILD | WS_VISIBLE | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS
		| TVS_FULLROWSELECT | TVS_INFOTIP;
	if (!m_wndBookmarks.Create(dwTreeStyle, rectDummy, &m_wndTabs, 3))
		return -1;
	::SetWindowTheme(m_wndBookmarks.GetSafeHwnd(), L"Explorer", nullptr);

	CString strPages, strBookmarks;
	VERIFY(strPages.LoadString(IDS_NAV_PAGES));
	VERIFY(strBookmarks.LoadString(IDS_NAV_BOOKMARKS));
	m_wndTabs.AddTab(&m_wndThumbnails, strPages, static_cast<UINT>(-1), FALSE);
	m_wndTabs.AddTab(&m_wndBookmarks, strBookmarks, static_cast<UINT>(-1), FALSE);

	m_wndBookmarks.Load(nullptr);
	return 0;
}

void CNavigationPane::OnSize(UINT nType, int cx, int cy)
{
	CDockablePane::OnSize(nType, cx, cy);
	if (m_wndTabs.GetSafeHwnd() != nullptr)
		m_wndTabs.SetWindowPos(nullptr, 0, 0, cx, cy, SWP_NOACTIVATE | SWP_NOZORDER);
}

void CNavigationPane::SetDocument(CRibbonPDFDoc* pDoc)
{
	m_wndThumbnails.SetDocument(pDoc);
	m_wndBookmarks.Load(pDoc);
}

void CNavigationPane::SetCurrentPage(int nPage)
{
	m_wndThumbnails.SetCurrentPage(nPage);
}

void CNavigationPane::InvalidatePage(int nPage)
{
	m_wndThumbnails.InvalidatePage(nPage);
}

void CNavigationPane::InvalidateThumbnails()
{
	m_wndThumbnails.InvalidateAll();
}
