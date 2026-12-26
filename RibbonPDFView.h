// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// RibbonPDFView.h : interface of the CRibbonPDFView class
//

#pragma once

#include "PageBitmapCache.h"
#include "PageRender.h"
#include "PrintLayout.h"

#include <map>
#include <set>
#include <vector>


// Shows the pages of the document one below another (continuous scrolling), in pairs
// (two pages side by side) or one page at a time, see CRibbonPDFApp::PageLayout.
// RibbonPDFView.cpp: layout, drawing, scrolling, zooming, printing.
// RibbonPDFViewText.cpp: text search and selection, links, comments, mouse input.

class CRibbonPDFView : public CScrollView
{
protected: // create from serialization only
	CRibbonPDFView() noexcept;
	DECLARE_DYNCREATE(CRibbonPDFView)

// Attributes
public:
	CRibbonPDFDoc* GetDocument() const;
	int GetCurrentPage() const { return m_nCurPage; }

// Operations
public:
	void GoToPage(int nPage);
	void GoToDest(FPDF_DEST dest);
	void ExecuteAction(FPDF_ACTION action);    // link and bookmark actions
	void SetPageCacheSize(int nMegabytes);
	void OnRenderOptionsChanged();     // night mode or fast rendering was switched

// Overrides
public:
	virtual void OnDraw(CDC* pDC);  // overridden to draw this view
	virtual void OnInitialUpdate();
	virtual BOOL OnScrollBy(CSize sizeScroll, BOOL bDoScroll = TRUE);
protected:
	virtual void OnUpdate(CView* pSender, LPARAM lHint, CObject* pHint);
	virtual BOOL OnPreparePrinting(CPrintInfo* pInfo);
	virtual void OnBeginPrinting(CDC* pDC, CPrintInfo* pInfo);
	virtual void OnPrint(CDC* pDC, CPrintInfo* pInfo);
	virtual void OnEndPrinting(CDC* pDC, CPrintInfo* pInfo);

// Implementation
public:
	virtual ~CRibbonPDFView();
#ifdef _DEBUG
	virtual void AssertValid() const;
	virtual void Dump(CDumpContext& dc) const;
#endif

protected:
	enum class ZoomMode { Custom, FitWidth, FitPage };
	enum : UINT_PTR { kAnimationTimer = 1, kRenderTimer, kSearchTimer };

	// A point inside a page that has to stay under the same client point
	// while the layout changes (zooming, resizing)
	struct ViewAnchor
	{
		int nPage;
		double fx, fy;      // position inside the page, as a fraction of its size
		CPoint ptClient;
	};

	// A character in the document
	struct TextPos
	{
		int nPage;
		int nChar;
		bool IsValid() const { return nPage >= 0; }
		bool operator<(const TextPos& other) const
			{ return nPage < other.nPage || (nPage == other.nPage && nChar < other.nChar); }
	};

	// --- Layout and zoom (RibbonPDFView.cpp) ---
	ZoomMode m_zoomMode;
	double m_dZoom;                 // 1.0 = 100%
	double m_dPixelsPerPoint;       // screen pixels per PDF point at 100%
	int m_nRotation;                // extra clockwise rotation, in 90 degree steps
	int m_nCurPage;
	int m_nShownPage;               // the only page laid out in the single page layout
	BOOL m_bTimerActive;            // the animation timer is running
	BOOL m_bInLayout;
	// Page positions in scroll coordinates. Pages in a row (two pages side by side) share
	// the top; m_rowBottoms[i] is the bottom of the row of page i. In the single page
	// layout the other pages are placed far above or below the shown one.
	std::vector<CRect> m_pageRects;
	std::vector<int> m_rowBottoms;
	CPageBitmapCache m_bitmapCache;

	// --- Background rendering: one part of a page at a time, in short slices ---
	struct RenderRequest
	{
		int nPage;
		CSize sizePage;
		int nRotation;
		CRect rcArea;               // relative to the page's top left corner
	};
	std::vector<RenderRequest> m_renderQueue;
	CPageRender m_render;
	std::set<int> m_failedPages;    // not retried until the layout changes
	BOOL m_bRenderTimer;

	// --- Smooth scrolling and zooming ---
	BOOL m_bScrollAnimating;
	double m_dScrollY;              // current and target vertical scroll positions
	double m_dScrollTargetY;
	BOOL m_bZoomAnimating;
	double m_dZoomTarget;
	ViewAnchor m_zoomAnchor;
	LONGLONG m_llLastFrame;         // QueryPerformanceCounter() of the previous animation step

	// --- Search, selection and comments (RibbonPDFViewText.cpp) ---
	CFindReplaceDialog* m_pFindDlg;
	CString m_strFind;
	DWORD m_dwFindFlags;
	TextPos m_matchPos;             // the current match: first character
	int m_nMatchLength;
	BOOL m_bSearching;              // a search runs in the background, page by page
	BOOL m_bSearchForward;
	int m_nSearchStartPage;
	int m_nSearchStep;              // pages searched so far
	std::map<int, std::vector<FS_RECTF>> m_pageMatches;  // all matches of visible pages
	TextPos m_selAnchor;            // selected characters, inclusive, in any order
	TextPos m_selFocus;
	BOOL m_bTracking;               // left button is down
	BOOL m_bDragged;
	CPoint m_ptDown;
	BOOL m_bClickOnLink;
	BOOL m_bPanning;                // the pages are being dragged with the mouse
	CPoint m_ptPanLast;
	int m_nSelAnnotPage;            // selected comment
	int m_nSelAnnotIndex;
	BOOL m_bNoteMode;               // next click places a note
	BOOL m_bTextMode;               // next click places text
	int m_nSelTextPage;             // selected added text (CRibbonPDFDoc::AddTextBlock)
	int m_nSelTextId;
	BOOL m_bMovingText;             // the left button is down on the selected text
	BOOL m_bTextDragged;
	CSize m_sizeTextMove;           // how far the text has been dragged, in pixels
	BOOL m_bPrintCurrentPage;       // "Print Current Page" is being prepared

	// --- Printing: sides of sheets, see CPrintLayout ---
	CPrintLayout m_printLayout;
	std::vector<int> m_printSides;  // the sides of this print job by MFC page number; -1: blank
	int m_nManualDuplexPass;        // turning the sheets over by hand: 1 = fronts, 2 = backs; 0 = no
	short m_nManualDuplexEdge;      // DMDUP_VERTICAL or DMDUP_HORIZONTAL, for the instructions

	// Layout
	BOOL HasPages() const { return !m_pageRects.empty(); }
	static BOOL IsSinglePageLayout();
	static int GetPagesPerRow();
	int GetRowStart(int nPage) const { return nPage - nPage % GetPagesPerRow(); }
	CSize GetPagePixelSize(int nPage) const;
	int FindPageAt(int y) const;                // the first page of the row at y
	int FindPageNear(CPoint ptScroll) const;    // the page of that row nearest to the point
	int PageFromPoint(CPoint ptScroll) const;
	CPoint GetClientCenter() const;
	int GetScrollMax(int nBar);
	void ScrollToClamped(CPoint pt);
	void RecalcLayout();
	void ShowPage(int nPage);   // single page layout: lay out this page instead of the shown one
	void SetPageLayout(int nLayout);
	BOOL FlipPageAtEdge(int nDirection);
	void UpdateFitZoom();
	ViewAnchor GetAnchor(CPoint ptClient) const;
	void RestoreAnchor(const ViewAnchor& anchor);
	void UpdateCurrentPage();
	void UpdateStatusBar();
	void ScrollToShow(const CRect& rcScroll);

	// Zoom and rotation
	void SetZoom(double dZoom, ZoomMode mode, CPoint ptAnchor);
	void ApplyZoom(double dZoom, const ViewAnchor& anchor);
	void AnimateZoomTo(double dZoom, CPoint ptAnchor);
	double GetZoomStep(BOOL bZoomIn) const;
	void Rotate(int nQuarterTurns);

	// Animation
	static BOOL SmoothScrollingEnabled();
	static BOOL SmoothZoomEnabled();
	void SmoothScrollBy(double dy);
	void ScrollHorizontally(int nWheelDelta);
	void StopAnimations();
	void StartAnimationTimer();
	void AnimationStep();

	// Drawing
	void DrawPageContent(CDC* pDC, CDC* pTileDC, int nPage, const CRect& rcPage, const CRect& rcVisible);
	void DrawOverlays(CDC* pDC, int nPage, const CRect& rcPage);

	// Background rendering
	void RequestRender(int nPage, const CRect& rcPage, const CRect& rcVisible);
	BOOL IsRequestValid(const RenderRequest& request) const;
	void RenderStep();
	void CancelRendering();
	void PrintPageAsBitmap(CDC* pDC, FPDF_PAGE page, const CRect& rcDest, int nRotation, int nMaxSide, int nFlags);
	void PrintPageInCell(CDC* pDC, CPrintInfo* pInfo, const CPrintCell& cell, BOOL bFit, BOOL bBorder);
	BOOL ShowPrintDialog(CPrintInfo* pInfo, CPrintOptions& options, std::vector<int>& pages);
	BOOL SetPrinterDuplex(CPrintInfo* pInfo, short nDuplex);

	// Coordinates (scroll coordinates = pixels in the whole laid out document)
	BOOL ScrollToPagePoint(int nPage, CPoint ptScroll, FS_POINTF& pt);
	CRect PageRectToScroll(int nPage, FPDF_PAGE page, const FS_RECTF& rc) const;

	// Text
	TextPos HitTestText(CPoint ptScroll, BOOL bNearest);
	void GetTextRects(int nPage, int nStart, int nCount, std::vector<FS_RECTF>& rects);
	BOOL GetSelectionOnPage(int nPage, int& nStart, int& nCount);
	BOOL HasSelection() const;
	void ClearSelection();
	CString GetSelectedText();
	const std::vector<FS_RECTF>& GetPageMatches(int nPage);
	void ResetSearch();
	void FindText(BOOL bForward);
	void SearchStep();
	void StopSearch();
	BOOL FindOnPage(int nPage, int nFrom, BOOL bForward, int& nIndex, int& nCount);

	// Links and comments
	BOOL HitTestLink(CPoint ptScroll, BOOL bActivate);
	void OpenUri(const CString& strUri);
	void AddTextMarkup(FPDF_ANNOTATION_SUBTYPE subtype);
	void SelectAnnot(int nPage, int nIndex);
	void EditNote(int nPage, int nIndex);
	void PlaceNote(CPoint ptScroll);

	// Added text
	int HitTestTextBlock(CPoint ptScroll, int& nPage);     // the Id or -1
	void SelectTextBlock(int nPage, int nId);
	void PlaceText(CPoint ptScroll);
	void EditTextBlock(int nPage, int nId);
	void ReportTextFailure(int nFont);

	// Mouse panning
	void StartPanning(CPoint point);
	void StopPanning();

// Generated message map functions
protected:
	afx_msg void OnFilePrintPreview();
	afx_msg void OnFilePrintCurrent();
	afx_msg LRESULT OnPrintBackSides(WPARAM wParam, LPARAM lParam);
	afx_msg void OnUpdatePrint(CCmdUI* pCmdUI);
	afx_msg void OnRButtonUp(UINT nFlags, CPoint point);
	afx_msg void OnContextMenu(CWnd* pWnd, CPoint point);
	afx_msg BOOL OnEraseBkgnd(CDC* pDC);
	afx_msg void OnSize(UINT nType, int cx, int cy);
	afx_msg void OnDestroy();
	afx_msg void OnTimer(UINT_PTR nIDEvent);
	afx_msg void OnKeyDown(UINT nChar, UINT nRepCnt, UINT nFlags);
	afx_msg BOOL OnMouseWheel(UINT nFlags, short zDelta, CPoint pt);
	afx_msg LRESULT OnMouseHWheel(WPARAM wParam, LPARAM lParam);
	afx_msg void OnLButtonDown(UINT nFlags, CPoint point);
	afx_msg void OnLButtonUp(UINT nFlags, CPoint point);
	afx_msg void OnMButtonDown(UINT nFlags, CPoint point);
	afx_msg void OnMButtonUp(UINT nFlags, CPoint point);
	afx_msg void OnLButtonDblClk(UINT nFlags, CPoint point);
	afx_msg void OnMouseMove(UINT nFlags, CPoint point);
	afx_msg void OnCaptureChanged(CWnd* pWnd);
	afx_msg BOOL OnSetCursor(CWnd* pWnd, UINT nHitTest, UINT message);
	afx_msg LRESULT OnFindReplace(WPARAM wParam, LPARAM lParam);
	afx_msg void OnFirstPage();
	afx_msg void OnPrevPage();
	afx_msg void OnNextPage();
	afx_msg void OnLastPage();
	afx_msg void OnUpdateFirstPrevPage(CCmdUI* pCmdUI);
	afx_msg void OnUpdateNextLastPage(CCmdUI* pCmdUI);
	afx_msg void OnZoomIn();
	afx_msg void OnZoomOut();
	afx_msg void OnZoomActual();
	afx_msg void OnFitWidth();
	afx_msg void OnFitPage();
	afx_msg void OnUpdateZoomIn(CCmdUI* pCmdUI);
	afx_msg void OnUpdateZoomOut(CCmdUI* pCmdUI);
	afx_msg void OnUpdateFitWidth(CCmdUI* pCmdUI);
	afx_msg void OnUpdateFitPage(CCmdUI* pCmdUI);
	afx_msg void OnRotateLeft();
	afx_msg void OnRotateRight();
	afx_msg void OnUpdateHasPages(CCmdUI* pCmdUI);
	afx_msg void OnViewPageLayout(UINT nID);
	afx_msg void OnUpdateViewPageLayout(CCmdUI* pCmdUI);
	afx_msg void OnViewFastRendering();
	afx_msg void OnUpdateViewFastRendering(CCmdUI* pCmdUI);
	afx_msg void OnEditFind();
	afx_msg void OnEditFindNext();
	afx_msg void OnEditFindPrev();
	afx_msg void OnEditCopy();
	afx_msg void OnUpdateEditCopy(CCmdUI* pCmdUI);
	afx_msg void OnEditSelectAll();
	afx_msg void OnAnnotHighlight();
	afx_msg void OnAnnotUnderline();
	afx_msg void OnAnnotStrikeout();
	afx_msg void OnUpdateTextMarkup(CCmdUI* pCmdUI);
	afx_msg void OnAnnotNote();
	afx_msg void OnUpdateAnnotNote(CCmdUI* pCmdUI);
	afx_msg void OnAnnotAddText();
	afx_msg void OnUpdateAnnotAddText(CCmdUI* pCmdUI);
	afx_msg void OnAnnotDelete();
	afx_msg void OnUpdateAnnotDelete(CCmdUI* pCmdUI);
	DECLARE_MESSAGE_MAP()
};

#ifndef _DEBUG  // debug version in RibbonPDFView.cpp
inline CRibbonPDFDoc* CRibbonPDFView::GetDocument() const
   { return reinterpret_cast<CRibbonPDFDoc*>(m_pDocument); }
#endif

