// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// NavigationPane.h : the docking pane with page thumbnails and bookmarks
//

#pragma once

#include "PageRender.h"

#include <fpdfview.h>

#include <map>
#include <set>
#include <vector>

class CRibbonPDFDoc;


// CThumbnailsWnd: scrollable list of page thumbnails, rendered in the background

class CThumbnailsWnd : public CWnd
{
public:
	CThumbnailsWnd();
	virtual ~CThumbnailsWnd();

	BOOL Create(CWnd* pParent, UINT nID);
	void SetDocument(CRibbonPDFDoc* pDoc);
	void SetCurrentPage(int nPage);
	void InvalidatePage(int nPage);
	void InvalidateAll();   // render all thumbnails again (night mode changed)

protected:
	BOOL HasDocument() const;
	void RecalcLayout();
	void UpdateScrollBar();
	void ScrollTo(int nPos);
	void GetVisibleRange(int& nFirst, int& nLast) const;
	int HitTest(CPoint point) const;
	CRect GetItemRect(int nPage) const;     // thumbnail and label, in client coordinates
	void RenderStep();
	void StartTimer();
	void ClearBitmaps();

	CRibbonPDFDoc* m_pDoc;
	int m_nPages;
	int m_nCurPage;
	int m_nScrollPos;
	int m_nTotalHeight;
	std::vector<CRect> m_thumbRects;        // in content coordinates
	std::map<int, HBITMAP> m_bitmaps;       // rendered at the current thumbnail size
	CPageRender m_render;                   // thumbnails are rendered in the background
	BOOL m_bTimerActive;

	afx_msg void OnPaint();
	afx_msg BOOL OnEraseBkgnd(CDC* pDC);
	afx_msg void OnSize(UINT nType, int cx, int cy);
	afx_msg void OnVScroll(UINT nSBCode, UINT nPos, CScrollBar* pScrollBar);
	afx_msg BOOL OnMouseWheel(UINT nFlags, short zDelta, CPoint pt);
	afx_msg void OnLButtonDown(UINT nFlags, CPoint point);
	afx_msg BOOL OnSetCursor(CWnd* pWnd, UINT nHitTest, UINT message);
	afx_msg void OnTimer(UINT_PTR nIDEvent);
	afx_msg void OnDestroy();
	DECLARE_MESSAGE_MAP()
};


// CBookmarksTree: the document outline; selecting an item goes to its destination

class CBookmarksTree : public CTreeCtrl
{
public:
	CBookmarksTree();
	void Load(CRibbonPDFDoc* pDoc);

protected:
	void AddChildren(FPDF_BOOKMARK parent, HTREEITEM hParent, int nDepth, std::set<FPDF_BOOKMARK>& visited);
	void Activate(HTREEITEM hItem);

	CRibbonPDFDoc* m_pDoc;
	int m_nItems;
	BOOL m_bSelectedByClick;

	afx_msg void OnSelChanged(NMHDR* pNMHDR, LRESULT* pResult);
	afx_msg void OnClick(NMHDR* pNMHDR, LRESULT* pResult);
	DECLARE_MESSAGE_MAP()
};


// CNavigationPane

class CNavigationPane : public CDockablePane
{
public:
	void SetDocument(CRibbonPDFDoc* pDoc);
	void SetCurrentPage(int nPage);
	void InvalidatePage(int nPage);
	void InvalidateThumbnails();

protected:
	CMFCTabCtrl m_wndTabs;
	CThumbnailsWnd m_wndThumbnails;
	CBookmarksTree m_wndBookmarks;

	afx_msg int OnCreate(LPCREATESTRUCT lpCreateStruct);
	afx_msg void OnSize(UINT nType, int cx, int cy);
	DECLARE_MESSAGE_MAP()
};
