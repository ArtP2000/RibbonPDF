// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// MainFrm.h : interface of the CMainFrame class
//

#pragma once
#include "Resource.h"
#include "NavigationPane.h"

class CRibbonPDFDoc;
class CRibbonPDFView;

// The ribbon's application button. MFC closes the window when it is double-clicked, as the
// window icon does (and as Office 2007 did); here a double click does nothing.
class CRibbonPDFApplicationButton : public CMFCRibbonApplicationButton
{
public:
	virtual void OnLButtonDblClk(CPoint /*point*/) {}
};

class CMainFrame : public CFrameWndEx
{

protected: // create from serialization only
	CMainFrame() noexcept;
	DECLARE_DYNCREATE(CMainFrame)

// Operations
public:
	void SetStatusPaneText(UINT nPaneID, const CString& strText);

	// Full screen: only the pages are shown, on the whole monitor
	BOOL IsFullScreenMode() const { return m_bFullScreenMode; }
	void SetFullScreenMode(BOOL bFullScreen);

	// Notifications from the view, passed on to the navigation pane and the ribbon
	void OnDocumentChanged(CRibbonPDFDoc* pDoc);
	void OnCurrentPageChanged(int nPage);
	void OnPageContentChanged(int nPage);

// Overrides
public:
	virtual void OnUpdateFrameTitle(BOOL bAddToTitle);

// Implementation
public:
	virtual ~CMainFrame();
#ifdef _DEBUG
	virtual void AssertValid() const;
	virtual void Dump(CDumpContext& dc) const;
#endif

protected:  // control bar embedded members
	CRibbonPDFApplicationButton m_appButton;    // declared first: the ribbon uses it until it is destroyed
	CMFCRibbonBar     m_wndRibbonBar;
	CMFCRibbonStatusBar  m_wndStatusBar;
	CNavigationPane   m_wndNavigationPane;

	CRibbonPDFDoc* m_pShownDoc; // the document the view shows (the SDI document lives as long as the frame)
	int m_nPageCount;
	CString m_strPageBoxText;   // what the page number box shows, "12 / 120"

	// What the full screen mode hides and restores
	BOOL m_bFullScreenMode;
	WINDOWPLACEMENT m_wpBeforeFullScreen;
	CRect m_rcFullScreenFrame;  // the frame window, larger than the monitor
	BOOL m_bStatusBarWasVisible;
	BOOL m_bNavigationPaneWasVisible;

	CRibbonPDFDoc* GetLoadedDocument();
	CRibbonPDFView* GetPdfView();
	void UpdatePageBox(int nPage, BOOL bForce);
	void SelectRibbonComboItem(UINT nID, int nItem);

// Generated message map functions
protected:
	afx_msg int OnCreate(LPCREATESTRUCT lpCreateStruct);
	afx_msg void OnClose();
	afx_msg void OnGetMinMaxInfo(MINMAXINFO* lpMMI);
	afx_msg void OnViewFullScreen();
	afx_msg void OnUpdateViewFullScreen(CCmdUI* pCmdUI);
	afx_msg void OnFilePrint();
	afx_msg void OnFilePrintPreview();
	afx_msg void OnUpdateFilePrintPreview(CCmdUI* pCmdUI);
	afx_msg void OnViewNavigationPane();
	afx_msg void OnUpdateViewNavigationPane(CCmdUI* pCmdUI);
	afx_msg void OnFileProperties();
	afx_msg void OnUpdateFileProperties(CCmdUI* pCmdUI);
	afx_msg void OnFileAttachments();
	afx_msg void OnUpdateFileAttachments(CCmdUI* pCmdUI);
	afx_msg void OnViewPageCache();
	afx_msg void OnViewLanguage();
	afx_msg void OnViewGotoPage();
	afx_msg void OnUpdateViewGotoPage(CCmdUI* pCmdUI);
	afx_msg void OnViewNightMode();
	afx_msg void OnUpdateViewNightMode(CCmdUI* pCmdUI);
	DECLARE_MESSAGE_MAP()
};
