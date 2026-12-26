// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// MainFrm.cpp : implementation of the CMainFrame class
//

#include "pch.h"
#include "framework.h"
#include "RibbonPDF.h"

#include "MainFrm.h"
#include "RibbonPDFDoc.h"
#include "RibbonPDFView.h"
#include "DocumentDialogs.h"

#include <fpdf_attachment.h>

#include <algorithm>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

// CMainFrame

IMPLEMENT_DYNCREATE(CMainFrame, CFrameWndEx)

BEGIN_MESSAGE_MAP(CMainFrame, CFrameWndEx)
	ON_WM_CREATE()
	ON_WM_CLOSE()
	ON_WM_GETMINMAXINFO()
	ON_COMMAND(ID_VIEW_FULLSCREEN, &CMainFrame::OnViewFullScreen)
	ON_UPDATE_COMMAND_UI(ID_VIEW_FULLSCREEN, &CMainFrame::OnUpdateViewFullScreen)
	ON_COMMAND(ID_FILE_PRINT, &CMainFrame::OnFilePrint)
	ON_COMMAND(ID_FILE_PRINT_DIRECT, &CMainFrame::OnFilePrint)
	ON_COMMAND(ID_FILE_PRINT_PREVIEW, &CMainFrame::OnFilePrintPreview)
	ON_UPDATE_COMMAND_UI(ID_FILE_PRINT_PREVIEW, &CMainFrame::OnUpdateFilePrintPreview)
	ON_COMMAND(ID_VIEW_NAVIGATION_PANE, &CMainFrame::OnViewNavigationPane)
	ON_UPDATE_COMMAND_UI(ID_VIEW_NAVIGATION_PANE, &CMainFrame::OnUpdateViewNavigationPane)
	ON_COMMAND(ID_FILE_PROPERTIES, &CMainFrame::OnFileProperties)
	ON_UPDATE_COMMAND_UI(ID_FILE_PROPERTIES, &CMainFrame::OnUpdateFileProperties)
	ON_COMMAND(ID_FILE_ATTACHMENTS, &CMainFrame::OnFileAttachments)
	ON_UPDATE_COMMAND_UI(ID_FILE_ATTACHMENTS, &CMainFrame::OnUpdateFileAttachments)
	ON_COMMAND(ID_VIEW_PAGE_CACHE, &CMainFrame::OnViewPageCache)
	ON_COMMAND(ID_VIEW_LANGUAGE, &CMainFrame::OnViewLanguage)
	ON_COMMAND(ID_VIEW_GOTO_PAGE, &CMainFrame::OnViewGotoPage)
	ON_UPDATE_COMMAND_UI(ID_VIEW_GOTO_PAGE, &CMainFrame::OnUpdateViewGotoPage)
	ON_COMMAND(ID_VIEW_NIGHT_MODE, &CMainFrame::OnViewNightMode)
	ON_UPDATE_COMMAND_UI(ID_VIEW_NIGHT_MODE, &CMainFrame::OnUpdateViewNightMode)
END_MESSAGE_MAP()

// CMainFrame construction/destruction

CMainFrame::CMainFrame() noexcept
	: m_pShownDoc(nullptr)
	, m_nPageCount(0)
	, m_bFullScreenMode(FALSE)
	, m_wpBeforeFullScreen()
	, m_rcFullScreenFrame(0, 0, 0, 0)
	, m_bStatusBarWasVisible(TRUE)
	, m_bNavigationPaneWasVisible(TRUE)
{
	m_wpBeforeFullScreen.length = sizeof(m_wpBeforeFullScreen);
}

CMainFrame::~CMainFrame()
{
}

int CMainFrame::OnCreate(LPCREATESTRUCT lpCreateStruct)
{
	if (CFrameWndEx::OnCreate(lpCreateStruct) == -1)
		return -1;

	BOOL bNameValid;

	// The application always uses the Windows 7 visual style
	CMFCVisualManager::SetDefaultManager(RUNTIME_CLASS(CMFCVisualManagerWindows7));

	m_wndRibbonBar.Create(this);
	m_wndRibbonBar.SetWindows7Look(TRUE);
	m_wndRibbonBar.SetApplicationButton(&m_appButton, CSize(45, 45));    // the XML fills it in
	m_wndRibbonBar.LoadFromResource(IDR_RIBBON);

	// Show the saved settings: the page cache size (the list items follow kPageCacheSizesMB)
	// and the language
	for (int i = 0; i < _countof(kPageCacheSizesMB); i++)
	{
		if (kPageCacheSizesMB[i] == theApp.m_nPageCacheMB)
			SelectRibbonComboItem(ID_VIEW_PAGE_CACHE, i);
	}
	SelectRibbonComboItem(ID_VIEW_LANGUAGE, theApp.m_nLanguage);

	if (!m_wndStatusBar.Create(this))
	{
		TRACE0("Failed to create status bar\n");
		return -1;      // fail to create
	}

	CString strTitlePane1;
	CString strTitlePane2;
	bNameValid = strTitlePane1.LoadString(IDS_STATUS_PANE1);
	ASSERT(bNameValid);
	bNameValid = strTitlePane2.LoadString(IDS_STATUS_PANE2);
	ASSERT(bNameValid);

	// The panes are sized for the longest text the view puts into them
	CString strFormat, strWidestPane1, strWidestPane2, strWidestPane3;
	bNameValid = strFormat.LoadString(IDS_STATUS_PAGE_LABEL);   // with a short page label
	ASSERT(bNameValid);
	strWidestPane1.Format(strFormat, _T("xxviii"), 88888, 88888);
	bNameValid = strFormat.LoadString(IDS_STATUS_ZOOM);
	ASSERT(bNameValid);
	strWidestPane2.Format(strFormat, 888);
	bNameValid = strFormat.LoadString(IDS_STATUS_SEARCHING);
	ASSERT(bNameValid);
	strWidestPane3.Format(strFormat, 88888, 88888);

	m_wndStatusBar.AddElement(new CMFCRibbonStatusBarPane(ID_STATUSBAR_PANE1, strTitlePane1, TRUE, nullptr, strWidestPane1), strTitlePane1);
	m_wndStatusBar.AddElement(new CMFCRibbonStatusBarPane(ID_STATUSBAR_PANE3, CString(), TRUE, nullptr, strWidestPane3), strWidestPane3);
	m_wndStatusBar.AddExtendedElement(new CMFCRibbonStatusBarPane(ID_STATUSBAR_PANE2, strTitlePane2, TRUE, nullptr, strWidestPane2), strTitlePane2);

	// enable Visual Studio 2005 style docking window behavior
	CDockingManager::SetDockingMode(DT_SMART);
	// enable Visual Studio 2005 style docking window auto-hide behavior
	EnableAutoHidePanes(CBRS_ALIGN_ANY);
	EnableDocking(CBRS_ALIGN_ANY);

	// Page thumbnails and bookmarks on the left
	CString strNavigation;
	bNameValid = strNavigation.LoadString(IDS_NAV_PANE);
	ASSERT(bNameValid);
	if (!m_wndNavigationPane.Create(strNavigation, this, CRect(0, 0, 220, 400), TRUE, ID_VIEW_NAVIGATION_PANE,
		WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | CBRS_LEFT | CBRS_FLOAT_MULTI))
	{
		TRACE0("Failed to create navigation pane\n");
		return -1;      // fail to create
	}
	m_wndNavigationPane.EnableDocking(CBRS_ALIGN_ANY);
	DockPane(&m_wndNavigationPane);

	return 0;
}

void CMainFrame::OnUpdateFrameTitle(BOOL bAddToTitle)
{
	// Show just the application name instead of "Untitled" while no PDF is open
	CRibbonPDFDoc* pDoc = DYNAMIC_DOWNCAST(CRibbonPDFDoc, GetActiveDocument());
	if (pDoc != nullptr && !pDoc->IsLoaded())
		bAddToTitle = FALSE;

	CFrameWndEx::OnUpdateFrameTitle(bAddToTitle);
}

// CMainFrame operations

void CMainFrame::SetStatusPaneText(UINT nPaneID, const CString& strText)
{
	// The view also reports while the frame is being destroyed
	if (m_wndStatusBar.GetSafeHwnd() == nullptr)
		return;

	CMFCRibbonBaseElement* pPane = m_wndStatusBar.FindElement(nPaneID);
	if (pPane != nullptr && strText != pPane->GetText())
	{
		pPane->SetText(strText);
		pPane->Redraw();
	}
}

void CMainFrame::OnDocumentChanged(CRibbonPDFDoc* pDoc)
{
	m_pShownDoc = pDoc;
	m_nPageCount = (pDoc != nullptr) ? pDoc->GetPageCount() : 0;
	m_wndNavigationPane.SetDocument(pDoc);
	UpdatePageBox(m_nPageCount > 0 ? 0 : -1, TRUE);
}

void CMainFrame::OnCurrentPageChanged(int nPage)
{
	m_wndNavigationPane.SetCurrentPage(nPage);
	UpdatePageBox(nPage, FALSE);
}

void CMainFrame::OnPageContentChanged(int nPage)
{
	m_wndNavigationPane.InvalidatePage(nPage);
}

void CMainFrame::UpdatePageBox(int nPage, BOOL bForce)
{
	CString strText;
	if (nPage >= 0 && m_nPageCount > 0)
	{
		// "iv (4 / 120)" when the page has its own label, otherwise "4 / 120"
		const CString strLabel = (m_pShownDoc != nullptr) ? m_pShownDoc->GetPageLabel(nPage) : CString();
		CString strFormat;
		if (strLabel.IsEmpty())
		{
			VERIFY(strFormat.LoadString(IDS_PAGE_OF));
			strText.Format(strFormat, nPage + 1, m_nPageCount);
		}
		else
		{
			VERIFY(strFormat.LoadString(IDS_PAGE_LABEL_OF));
			strText.Format(strFormat, static_cast<LPCTSTR>(strLabel), nPage + 1, m_nPageCount);
		}
	}
	if (strText == m_strPageBoxText && !bForce)
		return;

	// Do not overwrite what the user is typing
	CArray<CMFCRibbonBaseElement*, CMFCRibbonBaseElement*> boxes;
	m_wndRibbonBar.GetElementsByID(ID_VIEW_GOTO_PAGE, boxes);
	for (INT_PTR i = 0; i < boxes.GetSize(); i++)
	{
		CMFCRibbonEdit* pEdit = DYNAMIC_DOWNCAST(CMFCRibbonEdit, boxes[i]);
		if (pEdit != nullptr && (bForce || !pEdit->HasFocus()))
			pEdit->SetEditText(strText);
	}
	m_strPageBoxText = strText;
}

void CMainFrame::SetFullScreenMode(BOOL bFullScreen)
{
	if (bFullScreen == m_bFullScreenMode || (bFullScreen && IsPrintPreview()))
		return;

	CView* pView = GetActiveView();
	if (bFullScreen)
	{
		MONITORINFO mi = { sizeof(mi) };
		if (pView == nullptr || !GetWindowPlacement(&m_wpBeforeFullScreen)
			|| !::GetMonitorInfo(::MonitorFromWindow(GetSafeHwnd(), MONITOR_DEFAULTTONEAREST), &mi))
			return;

		// Hide the bars and the border of the pages, then enlarge the window so that the
		// pages cover the whole monitor and the window frame is off the screen, the way
		// MFC's own full screen mode does it. The window styles stay as they are.
		m_bFullScreenMode = TRUE;
		m_bStatusBarWasVisible = m_wndStatusBar.IsVisible();
		m_bNavigationPaneWasVisible = m_wndNavigationPane.IsVisible();

		// A maximized window cannot grow past the work area: make it a normal one first
		if (IsZoomed())
		{
			const CRect rcWork(mi.rcWork);
			WINDOWPLACEMENT wp = m_wpBeforeFullScreen;
			wp.showCmd = SW_SHOWNORMAL;
			wp.rcNormalPosition = CRect(0, 0, rcWork.Width(), rcWork.Height());    // workspace coordinates
			SetWindowPlacement(&wp);
		}

		m_wndRibbonBar.ShowPane(FALSE, TRUE, FALSE);
		m_wndStatusBar.ShowPane(FALSE, TRUE, FALSE);
		m_wndNavigationPane.ShowPane(FALSE, TRUE, FALSE);
		pView->ModifyStyleEx(WS_EX_CLIENTEDGE, 0, SWP_FRAMECHANGED);
		// Without the ribbon the window gets its caption back; measure after that
		SetWindowPos(nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
		RecalcLayout();

		CRect rcFrame, rcView;
		GetWindowRect(&rcFrame);
		pView->GetWindowRect(&rcView);
		const CRect rcMonitor(mi.rcMonitor);
		rcFrame.InflateRect(rcView.left - rcMonitor.left, rcView.top - rcMonitor.top,
			rcMonitor.right - rcView.right, rcMonitor.bottom - rcView.bottom);
		m_rcFullScreenFrame = rcFrame;
		SetWindowPos(nullptr, rcFrame.left, rcFrame.top, rcFrame.Width(), rcFrame.Height(), SWP_NOZORDER);
	}
	else
	{
		m_bFullScreenMode = FALSE;
		if (pView != nullptr)
			pView->ModifyStyleEx(0, WS_EX_CLIENTEDGE, SWP_FRAMECHANGED);
		m_wndRibbonBar.ShowPane(TRUE, TRUE, FALSE);
		m_wndStatusBar.ShowPane(m_bStatusBarWasVisible, TRUE, FALSE);
		m_wndNavigationPane.ShowPane(m_bNavigationPaneWasVisible, TRUE, FALSE);
		SetWindowPlacement(&m_wpBeforeFullScreen);
		// The ribbon draws the caption again
		SetWindowPos(nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
		RecalcLayout();
	}

	// Keys (Esc, arrows) go to the pages
	if (pView != nullptr)
		pView->SetFocus();
}

void CMainFrame::OnGetMinMaxInfo(MINMAXINFO* lpMMI)
{
	CFrameWndEx::OnGetMinMaxInfo(lpMMI);

	// The full screen window is larger than the monitor
	if (m_bFullScreenMode)
	{
		lpMMI->ptMaxSize.x = lpMMI->ptMaxTrackSize.x = (std::max)(lpMMI->ptMaxTrackSize.x, static_cast<LONG>(m_rcFullScreenFrame.Width()));
		lpMMI->ptMaxSize.y = lpMMI->ptMaxTrackSize.y = (std::max)(lpMMI->ptMaxTrackSize.y, static_cast<LONG>(m_rcFullScreenFrame.Height()));
	}
}

CRibbonPDFDoc* CMainFrame::GetLoadedDocument()
{
	CRibbonPDFDoc* pDoc = DYNAMIC_DOWNCAST(CRibbonPDFDoc, GetActiveDocument());
	return (pDoc != nullptr && pDoc->IsLoaded()) ? pDoc : nullptr;
}

CRibbonPDFView* CMainFrame::GetPdfView()
{
	return DYNAMIC_DOWNCAST(CRibbonPDFView, GetActiveView());
}

// CMainFrame diagnostics

#ifdef _DEBUG
void CMainFrame::AssertValid() const
{
	CFrameWndEx::AssertValid();
}

void CMainFrame::Dump(CDumpContext& dc) const
{
	CFrameWndEx::Dump(dc);
}
#endif //_DEBUG


// CMainFrame message handlers

void CMainFrame::OnClose()
{
	// The window position and the bars are saved on closing: save the normal ones
	SetFullScreenMode(FALSE);
	CFrameWndEx::OnClose();
}

void CMainFrame::OnViewFullScreen()
{
	SetFullScreenMode(!m_bFullScreenMode);
}

void CMainFrame::OnUpdateViewFullScreen(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(!IsPrintPreview());
	pCmdUI->SetCheck(m_bFullScreenMode);
}

void CMainFrame::OnFilePrint()
{
	if (IsPrintPreview())
	{
		PostMessage(WM_COMMAND, AFX_ID_PREVIEW_PRINT);
	}
}

void CMainFrame::OnFilePrintPreview()
{
	if (IsPrintPreview())
	{
		PostMessage(WM_COMMAND, AFX_ID_PREVIEW_CLOSE);  // force Print Preview mode closed
	}
}

void CMainFrame::OnUpdateFilePrintPreview(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(IsPrintPreview());
}

void CMainFrame::OnViewNavigationPane()
{
	m_wndNavigationPane.ShowPane(!m_wndNavigationPane.IsVisible(), FALSE, TRUE);
	RecalcLayout();
}

void CMainFrame::OnUpdateViewNavigationPane(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_wndNavigationPane.IsVisible());
}

void CMainFrame::OnFileProperties()
{
	CRibbonPDFDoc* pDoc = GetLoadedDocument();
	if (pDoc != nullptr)
	{
		CPropertiesDlg dlg(pDoc, this);
		dlg.DoModal();
	}
}

void CMainFrame::OnUpdateFileProperties(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(GetLoadedDocument() != nullptr);
}

void CMainFrame::OnFileAttachments()
{
	CRibbonPDFDoc* pDoc = GetLoadedDocument();
	if (pDoc != nullptr)
	{
		CAttachmentsDlg dlg(pDoc, this);
		dlg.DoModal();
	}
}

void CMainFrame::OnUpdateFileAttachments(CCmdUI* pCmdUI)
{
	CRibbonPDFDoc* pDoc = GetLoadedDocument();
	pCmdUI->Enable(pDoc != nullptr && FPDFDoc_GetAttachmentCount(pDoc->GetHandle()) > 0);
}

void CMainFrame::OnViewPageCache()
{
	CMFCRibbonComboBox* pCombo = DYNAMIC_DOWNCAST(CMFCRibbonComboBox,
		m_wndRibbonBar.FindByID(ID_VIEW_PAGE_CACHE, FALSE, TRUE));
	const int nItem = pCombo ? pCombo->GetCurSel() : -1;
	if (nItem < 0 || nItem >= _countof(kPageCacheSizesMB))
		return;

	// Applies at once: a smaller cache drops the oldest rendered pages
	theApp.SetPageCacheSize(kPageCacheSizesMB[nItem]);
	CRibbonPDFView* pView = GetPdfView();
	if (pView != nullptr)
		pView->SetPageCacheSize(kPageCacheSizesMB[nItem]);
}

void CMainFrame::SelectRibbonComboItem(UINT nID, int nItem)
{
	CArray<CMFCRibbonBaseElement*, CMFCRibbonBaseElement*> combos;
	m_wndRibbonBar.GetElementsByID(nID, combos);
	for (INT_PTR i = 0; i < combos.GetSize(); i++)
	{
		CMFCRibbonComboBox* pCombo = DYNAMIC_DOWNCAST(CMFCRibbonComboBox, combos[i]);
		if (pCombo != nullptr)
			pCombo->SelectItem(nItem);
	}
}

void CMainFrame::OnViewLanguage()
{
	CMFCRibbonComboBox* pCombo = DYNAMIC_DOWNCAST(CMFCRibbonComboBox,
		m_wndRibbonBar.FindByID(ID_VIEW_LANGUAGE, FALSE, TRUE));
	const int nItem = pCombo ? pCombo->GetCurSel() : -1;
	if (nItem < CRibbonPDFApp::kLanguageAuto || nItem > CRibbonPDFApp::kLanguageRussian || nItem == theApp.m_nLanguage)
		return;

	// The resources are loaded once, at startup
	theApp.SetLanguage(nItem);
	AfxMessageBox(IDS_LANGUAGE_RESTART, MB_ICONINFORMATION);
}

void CMainFrame::OnViewGotoPage()
{
	// Sent on Enter and when the box loses focus; the latter without a change is ignored
	CMFCRibbonEdit* pEdit = DYNAMIC_DOWNCAST(CMFCRibbonEdit, m_wndRibbonBar.FindByID(ID_VIEW_GOTO_PAGE, FALSE, TRUE));
	CRibbonPDFView* pView = GetPdfView();
	if (pEdit == nullptr || pView == nullptr || pEdit->GetEditText() == m_strPageBoxText)
		return;

	// A page label ("iv") comes first, then the page number: "45" and "45 / 120" both mean
	// page 45; in "iv (4 / 120)" the label counts
	CString strText = pEdit->GetEditText();
	strText.Trim();
	CRibbonPDFDoc* pDoc = m_pShownDoc;
	int nPage = (pDoc != nullptr) ? pDoc->FindPageByLabel(strText) : -1;
	if (nPage < 0 && pDoc != nullptr && strText.Find(_T('(')) > 0)
		nPage = pDoc->FindPageByLabel(strText.Left(strText.Find(_T('('))).Trim());
	if (nPage < 0)
		nPage = _ttoi(strText) - 1;
	if (nPage >= 0 && nPage < m_nPageCount)
		pView->GoToPage(nPage);

	UpdatePageBox(pView->GetCurrentPage(), TRUE);
}

void CMainFrame::OnUpdateViewGotoPage(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(GetLoadedDocument() != nullptr && GetPdfView() != nullptr && m_nPageCount > 0);
}

void CMainFrame::OnViewNightMode()
{
	theApp.SetNightMode(!theApp.m_bNightMode);
	CRibbonPDFView* pView = GetPdfView();
	if (pView != nullptr)
		pView->OnRenderOptionsChanged();
	m_wndNavigationPane.InvalidateThumbnails();
}

void CMainFrame::OnUpdateViewNightMode(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(theApp.m_bNightMode);
}
