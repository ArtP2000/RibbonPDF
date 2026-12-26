// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// RibbonPDFViewText.cpp : implementation of the CRibbonPDFView class: text search and
// selection, links, comments and mouse input. Layout and drawing are in RibbonPDFView.cpp.
//

#include "pch.h"
#include "framework.h"
#include "RibbonPDF.h"

#include "RibbonPDFDoc.h"
#include "RibbonPDFView.h"
#include "MainFrm.h"
#include "DocumentDialogs.h"

#include <fpdf_doc.h>

#include <algorithm>
#include <cstdlib>
#include <cwctype>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

namespace
{
	const int kTextHitTolerance = 4;        // pixels around a character that still hit it
	const double kNearestTextTolerance = 40; // points; used while dragging a selection
	const size_t kMaxMatchRectsPerPage = 2000;
	const int kSearchSliceMs = 30;          // search time per timer tick; see kRenderSliceMs

	LONGLONG GetDeadline(int nMilliseconds)
	{
		LARGE_INTEGER liNow, liFrequency;
		::QueryPerformanceCounter(&liNow);
		::QueryPerformanceFrequency(&liFrequency);
		return liNow.QuadPart + liFrequency.QuadPart * nMilliseconds / 1000;
	}

	BOOL IsPastDeadline(LONGLONG llDeadline)
	{
		LARGE_INTEGER liNow;
		::QueryPerformanceCounter(&liNow);
		return liNow.QuadPart >= llDeadline;
	}

	FPDF_WIDESTRING ToWide(const CString& str)
	{
		return reinterpret_cast<FPDF_WIDESTRING>(static_cast<LPCWSTR>(str));
	}

	bool IsWordChar(unsigned int ch)
	{
		return std::iswalnum(static_cast<wint_t>(ch)) || ch == L'_' || ch == L'\'';
	}
}

// CRibbonPDFView text

CRibbonPDFView::TextPos CRibbonPDFView::HitTestText(CPoint ptScroll, BOOL bNearest)
{
	const TextPos noText = { -1, 0 };
	const int nPage = bNearest ? (HasPages() ? FindPageNear(ptScroll) : -1) : PageFromPoint(ptScroll);
	if (nPage < 0)
		return noText;

	FS_POINTF pt;
	if (!ScrollToPagePoint(nPage, ptScroll, pt))
		return noText;
	FPDF_TEXTPAGE textPage = GetDocument()->GetTextPage(nPage);
	if (textPage == nullptr)
		return noText;

	const double dTolerance = kTextHitTolerance / (m_dZoom * m_dPixelsPerPoint);
	int nChar = FPDFText_GetCharIndexAtPos(textPage, pt.x, pt.y, dTolerance, dTolerance);
	if (nChar < 0 && bNearest)
		nChar = FPDFText_GetCharIndexAtPos(textPage, pt.x, pt.y, kNearestTextTolerance, kNearestTextTolerance);
	if (nChar < 0)
		return noText;

	const TextPos pos = { nPage, nChar };
	return pos;
}

void CRibbonPDFView::GetTextRects(int nPage, int nStart, int nCount, std::vector<FS_RECTF>& rects)
{
	FPDF_TEXTPAGE textPage = GetDocument()->GetTextPage(nPage);
	if (textPage == nullptr || nCount <= 0)
		return;

	const int nRects = FPDFText_CountRects(textPage, nStart, nCount);
	for (int i = 0; i < nRects; i++)
	{
		double left, top, right, bottom;
		if (FPDFText_GetRect(textPage, i, &left, &top, &right, &bottom))
		{
			const FS_RECTF rc = { static_cast<float>(left), static_cast<float>(top),
				static_cast<float>(right), static_cast<float>(bottom) };
			rects.push_back(rc);
		}
	}
}

BOOL CRibbonPDFView::HasSelection() const
{
	return m_selAnchor.IsValid() && m_selFocus.IsValid();
}

void CRibbonPDFView::ClearSelection()
{
	m_selAnchor.nPage = m_selFocus.nPage = -1;
}

BOOL CRibbonPDFView::GetSelectionOnPage(int nPage, int& nStart, int& nCount)
{
	if (!HasSelection())
		return FALSE;

	const TextPos first = (std::min)(m_selAnchor, m_selFocus);
	const TextPos last = (std::max)(m_selAnchor, m_selFocus);
	if (nPage < first.nPage || nPage > last.nPage)
		return FALSE;

	FPDF_TEXTPAGE textPage = GetDocument()->GetTextPage(nPage);
	if (textPage == nullptr)
		return FALSE;

	const int nChars = FPDFText_CountChars(textPage);
	nStart = (nPage == first.nPage) ? first.nChar : 0;
	const int nEnd = (std::min)((nPage == last.nPage) ? last.nChar : INT_MAX, nChars - 1);
	nCount = nEnd - nStart + 1;
	return nCount > 0;
}

CString CRibbonPDFView::GetSelectedText()
{
	CString strText;
	if (!HasSelection())
		return strText;

	const int nFirst = (std::min)(m_selAnchor, m_selFocus).nPage;
	const int nLast = (std::max)(m_selAnchor, m_selFocus).nPage;
	for (int nPage = nFirst; nPage <= nLast; nPage++)
	{
		int nStart, nCount;
		if (!GetSelectionOnPage(nPage, nStart, nCount))
			continue;

		// The buffer needs room for the terminating zero
		CString strPage;
		FPDF_TEXTPAGE textPage = GetDocument()->GetTextPage(nPage);
		const int nWritten = FPDFText_GetText(textPage, nStart, nCount,
			reinterpret_cast<unsigned short*>(strPage.GetBuffer(nCount + 1)));
		strPage.ReleaseBuffer((std::max)(nWritten - 1, 0));

		if (!strText.IsEmpty())
			strText += _T("\r\n");
		strText += strPage;
	}
	return strText;
}

// CRibbonPDFView search

void CRibbonPDFView::ResetSearch()
{
	m_matchPos.nPage = -1;
	m_nMatchLength = 0;
	m_pageMatches.clear();
}

const std::vector<FS_RECTF>& CRibbonPDFView::GetPageMatches(int nPage)
{
	auto it = m_pageMatches.find(nPage);
	if (it != m_pageMatches.end())
		return it->second;

	std::vector<FS_RECTF>& rects = m_pageMatches[nPage];
	FPDF_TEXTPAGE textPage = GetDocument()->GetTextPage(nPage);
	if (textPage == nullptr || m_strFind.IsEmpty())
		return rects;

	ScopedFPDFTextFind find(FPDFText_FindStart(textPage, ToWide(m_strFind), m_dwFindFlags, 0));
	while (find && FPDFText_FindNext(find.get()) && rects.size() < kMaxMatchRectsPerPage)
		GetTextRects(nPage, FPDFText_GetSchResultIndex(find.get()), FPDFText_GetSchCount(find.get()), rects);
	return rects;
}

BOOL CRibbonPDFView::FindOnPage(int nPage, int nFrom, BOOL bForward, int& nIndex, int& nCount)
{
	FPDF_TEXTPAGE textPage = GetDocument()->GetTextPage(nPage);
	if (textPage == nullptr)
		return FALSE;

	// Forward: the first match starting at nFrom or later.
	// Backward: the last match ending at nFrom or earlier; -1 means the end of the page.
	ScopedFPDFTextFind find(FPDFText_FindStart(textPage, ToWide(m_strFind), m_dwFindFlags, nFrom));
	if (!find || !(bForward ? FPDFText_FindNext(find.get()) : FPDFText_FindPrev(find.get())))
		return FALSE;

	nIndex = FPDFText_GetSchResultIndex(find.get());
	nCount = FPDFText_GetSchCount(find.get());
	return nCount > 0;
}

void CRibbonPDFView::FindText(BOOL bForward)
{
	if (!HasPages() || m_strFind.IsEmpty())
		return;

	// The search runs page by page on a timer, so that the program keeps responding and
	// the search can be cancelled with Esc. It continues from the current match, or starts
	// on the current page.
	StopSearch();
	m_bSearching = TRUE;
	m_bSearchForward = bForward;
	m_nSearchStartPage = m_matchPos.IsValid() ? m_matchPos.nPage : m_nCurPage;
	m_nSearchStep = 0;
	SetTimer(kSearchTimer, 1, nullptr);
	SearchStep();   // a match nearby shows up at once
}

void CRibbonPDFView::SearchStep()
{
	if (!m_bSearching)
		return;

	const int nPages = static_cast<int>(m_pageRects.size());
	if (nPages == 0)
	{
		StopSearch();
		return;
	}
	const BOOL bHaveMatch = m_matchPos.IsValid();
	const LONGLONG llDeadline = GetDeadline(kSearchSliceMs);

	// One extra step wraps around to the part of the start page before the current match
	while (m_nSearchStep <= nPages)
	{
		const int nStep = m_nSearchStep++;
		const int nPage = m_bSearchForward ? (m_nSearchStartPage + nStep) % nPages
			: (m_nSearchStartPage - nStep + nPages) % nPages;
		int nFrom = m_bSearchForward ? 0 : -1;
		BOOL bSkip = FALSE;
		if (nStep == 0 && bHaveMatch)
		{
			nFrom = m_bSearchForward ? m_matchPos.nChar + 1 : m_matchPos.nChar - 1;
			bSkip = nFrom < 0;  // the current match starts the page: nothing before it
		}

		int nIndex, nCount;
		if (!bSkip && FindOnPage(nPage, nFrom, m_bSearchForward, nIndex, nCount))
		{
			StopSearch();
			m_matchPos.nPage = nPage;
			m_matchPos.nChar = nIndex;
			m_nMatchLength = nCount;

			// Scroll the match into view
			ShowPage(nPage);
			std::vector<FS_RECTF> rects;
			GetTextRects(nPage, nIndex, nCount, rects);
			FPDF_PAGE page = GetDocument()->GetPage(nPage);
			CRect rcMatch(m_pageRects[nPage].TopLeft(), CSize(1, 1));
			if (page != nullptr && !rects.empty())
			{
				rcMatch = PageRectToScroll(nPage, page, rects.front());
				for (const FS_RECTF& rc : rects)
					rcMatch.UnionRect(rcMatch, PageRectToScroll(nPage, page, rc));
			}
			ScrollToShow(rcMatch);
			Invalidate();
			return;
		}

		if (IsPastDeadline(llDeadline))
			break;
	}

	if (m_nSearchStep > nPages)
	{
		StopSearch();
		CString strMessage;
		AfxFormatString1(strMessage, IDS_FIND_NOT_FOUND, m_strFind);
		AfxMessageBox(strMessage, MB_ICONINFORMATION);
		return;
	}

	CMainFrame* pFrame = DYNAMIC_DOWNCAST(CMainFrame, GetParentFrame());
	if (pFrame != nullptr)
	{
		CString strFormat, strStatus;
		VERIFY(strFormat.LoadString(IDS_STATUS_SEARCHING));
		strStatus.Format(strFormat, m_nSearchStep, nPages);
		pFrame->SetStatusPaneText(ID_STATUSBAR_PANE3, strStatus);
	}
}

void CRibbonPDFView::StopSearch()
{
	if (!m_bSearching)
		return;

	m_bSearching = FALSE;
	if (GetSafeHwnd() != nullptr)
		KillTimer(kSearchTimer);

	CMainFrame* pFrame = DYNAMIC_DOWNCAST(CMainFrame, GetParentFrame());
	if (pFrame != nullptr)
		pFrame->SetStatusPaneText(ID_STATUSBAR_PANE3, CString());
}

LRESULT CRibbonPDFView::OnFindReplace(WPARAM /*wParam*/, LPARAM lParam)
{
	CFindReplaceDialog* pDlg = CFindReplaceDialog::GetNotifier(lParam);
	if (pDlg == nullptr)
		return 0;

	if (pDlg->IsTerminating())
	{
		m_pFindDlg = nullptr;
		return 0;
	}

	if (pDlg->FindNext())
	{
		const DWORD dwFlags = (pDlg->MatchCase() ? FPDF_MATCHCASE : 0) | (pDlg->MatchWholeWord() ? FPDF_MATCHWHOLEWORD : 0);
		if (pDlg->GetFindString() != m_strFind || dwFlags != m_dwFindFlags)
		{
			m_strFind = pDlg->GetFindString();
			m_dwFindFlags = dwFlags;
			ResetSearch();
			Invalidate();
		}
		FindText(pDlg->SearchDown());
	}
	return 0;
}

void CRibbonPDFView::OnEditFind()
{
	if (m_pFindDlg != nullptr)
	{
		m_pFindDlg->ShowWindow(SW_SHOW);
		m_pFindDlg->SetActiveWindow();
		return;
	}

	// Start with the selected text if it is a short single line
	CString strInitial = m_strFind;
	if (HasSelection())
	{
		CString strSelected = GetSelectedText();
		strSelected.Trim();
		if (!strSelected.IsEmpty() && strSelected.GetLength() < 100 && strSelected.FindOneOf(_T("\r\n")) < 0)
			strInitial = strSelected;
	}

	DWORD dwFlags = FR_DOWN;
	if (m_dwFindFlags & FPDF_MATCHCASE)
		dwFlags |= FR_MATCHCASE;
	if (m_dwFindFlags & FPDF_MATCHWHOLEWORD)
		dwFlags |= FR_WHOLEWORD;

	m_pFindDlg = new CFindReplaceDialog;    // deletes itself when closed
	if (!m_pFindDlg->Create(TRUE, strInitial, nullptr, dwFlags, this))
	{
		delete m_pFindDlg;
		m_pFindDlg = nullptr;
	}
}

void CRibbonPDFView::OnEditFindNext()
{
	if (m_strFind.IsEmpty())
		OnEditFind();
	else
		FindText(TRUE);
}

void CRibbonPDFView::OnEditFindPrev()
{
	if (m_strFind.IsEmpty())
		OnEditFind();
	else
		FindText(FALSE);
}

// CRibbonPDFView clipboard

void CRibbonPDFView::OnEditCopy()
{
	if (!HasSelection() || !GetDocument()->CanCopy())
		return;

	CWaitCursor wait;
	const CString strText = GetSelectedText();
	if (strText.IsEmpty() || !OpenClipboard())
		return;

	::EmptyClipboard();
	const SIZE_T cbText = (strText.GetLength() + 1) * sizeof(WCHAR);
	HGLOBAL hText = ::GlobalAlloc(GMEM_MOVEABLE, cbText);
	if (hText != nullptr)
	{
		memcpy(::GlobalLock(hText), static_cast<LPCWSTR>(strText), cbText);
		::GlobalUnlock(hText);
		if (::SetClipboardData(CF_UNICODETEXT, hText) == nullptr)
			::GlobalFree(hText);
	}
	::CloseClipboard();
}

void CRibbonPDFView::OnUpdateEditCopy(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasSelection() && GetDocument()->CanCopy());
}

void CRibbonPDFView::OnEditSelectAll()
{
	if (!HasPages())
		return;

	// The end is clamped to the last character of the last page when used
	m_selAnchor.nPage = 0;
	m_selAnchor.nChar = 0;
	m_selFocus.nPage = static_cast<int>(m_pageRects.size()) - 1;
	m_selFocus.nChar = INT_MAX;
	Invalidate();
}

// CRibbonPDFView links

BOOL CRibbonPDFView::HitTestLink(CPoint ptScroll, BOOL bActivate)
{
	const int nPage = PageFromPoint(ptScroll);
	FS_POINTF pt;
	if (nPage < 0 || !ScrollToPagePoint(nPage, ptScroll, pt))
		return FALSE;

	CRibbonPDFDoc* pDoc = GetDocument();
	FPDF_LINK link = FPDFLink_GetLinkAtPoint(pDoc->GetPage(nPage), pt.x, pt.y);
	if (link != nullptr)
	{
		if (bActivate)
		{
			FPDF_DEST dest = FPDFLink_GetDest(pDoc->GetHandle(), link);
			if (dest != nullptr)
				GoToDest(dest);
			else if (FPDF_ACTION action = FPDFLink_GetAction(link))
				ExecuteAction(action);
		}
		return TRUE;
	}

	// Addresses written as plain text
	FPDF_PAGELINK webLinks = pDoc->GetWebLinks(nPage);
	const int nLinks = webLinks ? FPDFLink_CountWebLinks(webLinks) : 0;
	for (int i = 0; i < nLinks; i++)
	{
		const int nRects = FPDFLink_CountRects(webLinks, i);
		for (int j = 0; j < nRects; j++)
		{
			double left, top, right, bottom;
			if (FPDFLink_GetRect(webLinks, i, j, &left, &top, &right, &bottom)
				&& pt.x >= left && pt.x <= right && pt.y >= bottom && pt.y <= top)
			{
				if (bActivate)
				{
					const int cchUrl = FPDFLink_GetURL(webLinks, i, nullptr, 0);
					CString strUrl;
					if (cchUrl > 1)
					{
						FPDFLink_GetURL(webLinks, i, reinterpret_cast<unsigned short*>(strUrl.GetBuffer(cchUrl)), cchUrl);
						strUrl.ReleaseBuffer(cchUrl - 1);
						OpenUri(strUrl);
					}
				}
				return TRUE;
			}
		}
	}
	return FALSE;
}

void CRibbonPDFView::ExecuteAction(FPDF_ACTION action)
{
	CRibbonPDFDoc* pDoc = GetDocument();
	switch (FPDFAction_GetType(action))
	{
	case PDFACTION_GOTO:
		if (FPDF_DEST dest = FPDFAction_GetDest(pDoc->GetHandle(), action))
			GoToDest(dest);
		break;

	case PDFACTION_URI:
	{
		// The URI is 7-bit ASCII and includes the terminating zero
		const unsigned long cbUri = FPDFAction_GetURIPath(pDoc->GetHandle(), action, nullptr, 0);
		if (cbUri > 1)
		{
			CStringA strUri;
			FPDFAction_GetURIPath(pDoc->GetHandle(), action, strUri.GetBuffer(cbUri), cbUri);
			strUri.ReleaseBuffer(cbUri - 1);
			OpenUri(CString(strUri));
		}
		break;
	}

	default:
		// Launching programs and opening other files are not supported on purpose
		break;
	}
}

void CRibbonPDFView::OpenUri(const CString& strUri)
{
	// Web and mail links open directly; anything else (files, custom protocols) is confirmed first
	CString strLower = strUri;
	strLower.MakeLower();
	const BOOL bSafe = strLower.Find(_T("http://")) == 0 || strLower.Find(_T("https://")) == 0
		|| strLower.Find(_T("mailto:")) == 0;
	if (!bSafe)
	{
		CString strMessage;
		AfxFormatString1(strMessage, IDS_LINK_CONFIRM, strUri);
		if (AfxMessageBox(strMessage, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
			return;
	}
	::ShellExecute(GetSafeHwnd(), _T("open"), strUri, nullptr, nullptr, SW_SHOWNORMAL);
}

// CRibbonPDFView comments

void CRibbonPDFView::SelectAnnot(int nPage, int nIndex)
{
	// One object is selected at a time: a comment or added text
	if (nPage >= 0 && nIndex >= 0)
		SelectTextBlock(-1, -1);

	if (nPage != m_nSelAnnotPage || nIndex != m_nSelAnnotIndex)
	{
		m_nSelAnnotPage = (nIndex >= 0) ? nPage : -1;
		m_nSelAnnotIndex = (nPage >= 0) ? nIndex : -1;
		Invalidate();
	}
}

void CRibbonPDFView::AddTextMarkup(FPDF_ANNOTATION_SUBTYPE subtype)
{
	CRibbonPDFDoc* pDoc = GetDocument();
	if (!HasSelection() || !pDoc->CanAnnotate())
		return;

	CWaitCursor wait;
	const int nFirst = (std::min)(m_selAnchor, m_selFocus).nPage;
	const int nLast = (std::max)(m_selAnchor, m_selFocus).nPage;
	for (int nPage = nFirst; nPage <= nLast; nPage++)
	{
		int nStart, nCount;
		std::vector<FS_RECTF> rects;
		if (GetSelectionOnPage(nPage, nStart, nCount))
			GetTextRects(nPage, nStart, nCount, rects);
		if (!rects.empty())
			pDoc->AddTextMarkup(nPage, subtype, rects);
	}

	ClearSelection();
	Invalidate();
}

void CRibbonPDFView::EditNote(int nPage, int nIndex)
{
	CRibbonPDFDoc* pDoc = GetDocument();
	SelectAnnot(nPage, nIndex);
	UpdateWindow();

	CNoteDlg dlg(this);
	dlg.m_strText = pDoc->GetAnnotString(nPage, nIndex, "Contents");
	dlg.m_strAuthor = pDoc->GetAnnotString(nPage, nIndex, "T");
	dlg.m_bReadOnly = !pDoc->CanAnnotate();
	dlg.m_bCanDelete = pDoc->CanAnnotate();

	const CString strOriginal = dlg.m_strText;
	const INT_PTR nResult = dlg.DoModal();
	if (nResult == IDOK && !dlg.m_bReadOnly && dlg.m_strText != strOriginal)
	{
		pDoc->SetAnnotContents(nPage, nIndex, dlg.m_strText);
	}
	else if (nResult == CNoteDlg::IDDELETE)
	{
		SelectAnnot(-1, -1);
		pDoc->DeleteAnnot(nPage, nIndex);
	}
}

void CRibbonPDFView::PlaceNote(CPoint ptScroll)
{
	m_bNoteMode = FALSE;

	const int nPage = PageFromPoint(ptScroll);
	FS_POINTF pt;
	if (nPage < 0 || !ScrollToPagePoint(nPage, ptScroll, pt))
		return;

	CNoteDlg dlg(this);
	if (dlg.DoModal() == IDOK)
		GetDocument()->AddNote(nPage, pt, dlg.m_strText);
}

void CRibbonPDFView::OnAnnotHighlight()
{
	AddTextMarkup(FPDF_ANNOT_HIGHLIGHT);
}

void CRibbonPDFView::OnAnnotUnderline()
{
	AddTextMarkup(FPDF_ANNOT_UNDERLINE);
}

void CRibbonPDFView::OnAnnotStrikeout()
{
	AddTextMarkup(FPDF_ANNOT_STRIKEOUT);
}

void CRibbonPDFView::OnUpdateTextMarkup(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasSelection() && GetDocument()->CanAnnotate());
}

void CRibbonPDFView::OnAnnotNote()
{
	if (GetDocument()->CanAnnotate())
	{
		m_bNoteMode = !m_bNoteMode;
		m_bTextMode = FALSE;
	}
}

void CRibbonPDFView::OnUpdateAnnotNote(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasPages() && GetDocument()->CanAnnotate());
	pCmdUI->SetCheck(m_bNoteMode);
}

void CRibbonPDFView::OnAnnotAddText()
{
	if (GetDocument()->CanEditContent())
	{
		m_bTextMode = !m_bTextMode;
		m_bNoteMode = FALSE;
	}
}

void CRibbonPDFView::OnUpdateAnnotAddText(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(HasPages() && GetDocument()->CanEditContent());
	pCmdUI->SetCheck(m_bTextMode);
}

void CRibbonPDFView::OnAnnotDelete()
{
	CRibbonPDFDoc* pDoc = GetDocument();
	if (m_nSelTextPage >= 0 && pDoc->CanEditContent())
	{
		const int nPage = m_nSelTextPage;
		const int nId = m_nSelTextId;
		SelectTextBlock(-1, -1);
		pDoc->DeleteTextBlock(nPage, nId);
		return;
	}
	if (m_nSelAnnotPage < 0 || !pDoc->CanAnnotate())
		return;

	const int nPage = m_nSelAnnotPage;
	const int nIndex = m_nSelAnnotIndex;
	SelectAnnot(-1, -1);
	pDoc->DeleteAnnot(nPage, nIndex);
}

void CRibbonPDFView::OnUpdateAnnotDelete(CCmdUI* pCmdUI)
{
	CRibbonPDFDoc* pDoc = GetDocument();
	pCmdUI->Enable((m_nSelTextPage >= 0 && pDoc->CanEditContent()) || (m_nSelAnnotPage >= 0 && pDoc->CanAnnotate()));
}

// CRibbonPDFView added text

int CRibbonPDFView::HitTestTextBlock(CPoint ptScroll, int& nPage)
{
	nPage = PageFromPoint(ptScroll);
	FS_POINTF pt;
	if (nPage < 0 || !GetDocument()->CanEditContent() || !ScrollToPagePoint(nPage, ptScroll, pt))
		return -1;
	return GetDocument()->HitTestTextBlock(nPage, pt);
}

void CRibbonPDFView::SelectTextBlock(int nPage, int nId)
{
	if (nPage >= 0 && nId >= 0)
		SelectAnnot(-1, -1);

	if (nPage != m_nSelTextPage || nId != m_nSelTextId)
	{
		m_nSelTextPage = (nId >= 0) ? nPage : -1;
		m_nSelTextId = (nPage >= 0) ? nId : -1;
		Invalidate();
	}
}

void CRibbonPDFView::ReportTextFailure(int nFont)
{
	CString strMessage;
	AfxFormatString1(strMessage, IDS_TEXT_FAILED, CRibbonPDFDoc::GetTextFontName(nFont));
	AfxMessageBox(strMessage, MB_ICONEXCLAMATION);
}

// The clicked point becomes the top left corner of the text
void CRibbonPDFView::PlaceText(CPoint ptScroll)
{
	m_bTextMode = FALSE;

	const int nPage = PageFromPoint(ptScroll);
	FS_POINTF pt;
	if (nPage < 0 || !ScrollToPagePoint(nPage, ptScroll, pt))
		return;

	CTextDlg dlg(this);
	dlg.m_nFont = theApp.m_nTextFont;
	dlg.m_fSize = theApp.m_fTextSize;
	dlg.m_color = theApp.m_clrText;
	if (dlg.DoModal() != IDOK)
		return;
	theApp.SetTextStyle(dlg.m_nFont, dlg.m_fSize, dlg.m_color);

	CWaitCursor wait;   // the first text in a font reads the font file
	const CRibbonPDFDoc::TextStyle style = { dlg.m_nFont, dlg.m_fSize, dlg.m_color };
	const int nId = GetDocument()->AddTextBlock(nPage, pt, dlg.m_strText, style);
	if (nId < 0)
		ReportTextFailure(dlg.m_nFont);
	else
		SelectTextBlock(nPage, nId);
}

void CRibbonPDFView::EditTextBlock(int nPage, int nId)
{
	CRibbonPDFDoc* pDoc = GetDocument();
	CTextDlg dlg(this);
	CRibbonPDFDoc::TextStyle style;
	if (!pDoc->GetTextBlock(nPage, nId, dlg.m_strText, style))
		return;
	SelectTextBlock(nPage, nId);
	UpdateWindow();

	const CString strOriginal = dlg.m_strText;
	dlg.m_nFont = style.nFont;
	dlg.m_fSize = style.fSize;
	dlg.m_color = style.color;
	dlg.m_bCanDelete = TRUE;
	const INT_PTR nResult = dlg.DoModal();
	if (nResult == IDOK)
	{
		theApp.SetTextStyle(dlg.m_nFont, dlg.m_fSize, dlg.m_color);
		if (dlg.m_strText == strOriginal && dlg.m_nFont == style.nFont && dlg.m_fSize == style.fSize
			&& dlg.m_color == style.color)
			return;

		CWaitCursor wait;
		const CRibbonPDFDoc::TextStyle newStyle = { dlg.m_nFont, dlg.m_fSize, dlg.m_color };
		if (!pDoc->ChangeTextBlock(nPage, nId, dlg.m_strText, newStyle))
			ReportTextFailure(dlg.m_nFont);
	}
	else if (nResult == CTextDlg::IDDELETE)
	{
		SelectTextBlock(-1, -1);
		pDoc->DeleteTextBlock(nPage, nId);
	}
}

// CRibbonPDFView mouse input

void CRibbonPDFView::OnLButtonDown(UINT nFlags, CPoint point)
{
	SetFocus();
	if (!HasPages())
		return;

	const CPoint ptScroll = point + GetScrollPosition();
	if (m_bNoteMode)
	{
		PlaceNote(ptScroll);
		return;
	}
	if (m_bTextMode)
	{
		PlaceText(ptScroll);
		return;
	}

	// Shift+click extends the selection
	if ((nFlags & MK_SHIFT) != 0 && m_selAnchor.IsValid())
	{
		m_bTracking = TRUE;
		m_bDragged = FALSE;
		m_ptDown = point;
		SetCapture();

		const TextPos pos = HitTestText(ptScroll, TRUE);
		if (pos.IsValid())
		{
			m_selFocus = pos;
			m_bDragged = TRUE;
			Invalidate();
		}
		return;
	}

	// A click selects a comment or follows a link; dragging selects text
	const BOOL bOnLink = HitTestLink(ptScroll, FALSE);
	const int nPage = PageFromPoint(ptScroll);
	int nAnnot = -1;
	FS_POINTF pt;
	if (!bOnLink && nPage >= 0 && ScrollToPagePoint(nPage, ptScroll, pt))
		nAnnot = GetDocument()->HitTestAnnot(nPage, pt);
	SelectAnnot(bOnLink ? -1 : nPage, nAnnot);

	// Added text is selected, and dragging it moves it
	int nTextPage = -1;
	const int nTextId = (!bOnLink && nAnnot < 0) ? HitTestTextBlock(ptScroll, nTextPage) : -1;
	SelectTextBlock(nTextPage, nTextId);

	if (HasSelection())
		Invalidate();
	ClearSelection();

	if (nTextId >= 0)
	{
		m_bMovingText = TRUE;
		m_bTextDragged = FALSE;
		m_sizeTextMove = CSize(0, 0);
		m_ptDown = point;
		SetCapture();
		return;
	}

	// Dragging the background or a page without text (a scan) moves the pages instead
	FPDF_TEXTPAGE textPage = (nPage >= 0) ? GetDocument()->GetTextPage(nPage) : nullptr;
	if (!bOnLink && nAnnot < 0 && (textPage == nullptr || FPDFText_CountChars(textPage) <= 0))
	{
		StartPanning(point);
		return;
	}

	m_bTracking = TRUE;
	m_bDragged = FALSE;
	m_bClickOnLink = bOnLink;
	m_ptDown = point;
	SetCapture();
	m_selAnchor = HitTestText(ptScroll, FALSE);
}

void CRibbonPDFView::OnMButtonDown(UINT /*nFlags*/, CPoint point)
{
	SetFocus();
	if (HasPages() && !m_bTracking)
		StartPanning(point);
}

void CRibbonPDFView::OnMButtonUp(UINT nFlags, CPoint point)
{
	CScrollView::OnMButtonUp(nFlags, point);
	StopPanning();
}

void CRibbonPDFView::StartPanning(CPoint point)
{
	StopAnimations();
	m_bPanning = TRUE;
	m_ptPanLast = point;
	SetCapture();
	::SetCursor(::LoadCursor(nullptr, IDC_SIZEALL));
}

void CRibbonPDFView::StopPanning()
{
	if (!m_bPanning)
		return;
	m_bPanning = FALSE;
	if (GetCapture() == this)
		ReleaseCapture();
}

void CRibbonPDFView::OnMouseMove(UINT nFlags, CPoint point)
{
	CScrollView::OnMouseMove(nFlags, point);
	if (m_bPanning)
	{
		// The pages follow the mouse
		const CSize sizeScroll = m_ptPanLast - point;
		m_ptPanLast = point;
		if (sizeScroll != CSize(0, 0))
		{
			OnScrollBy(sizeScroll);
			UpdateWindow();
		}
		return;
	}
	if (m_bMovingText)
	{
		// The frame follows the mouse; the text moves when the button is released
		if (!m_bTextDragged)
		{
			if (std::abs(point.x - m_ptDown.x) < ::GetSystemMetrics(SM_CXDRAG)
				&& std::abs(point.y - m_ptDown.y) < ::GetSystemMetrics(SM_CYDRAG))
				return;
			m_bTextDragged = TRUE;
		}
		m_sizeTextMove = point - m_ptDown;
		Invalidate();
		return;
	}
	if (!m_bTracking)
		return;

	if (!m_bDragged)
	{
		if (std::abs(point.x - m_ptDown.x) < ::GetSystemMetrics(SM_CXDRAG)
			&& std::abs(point.y - m_ptDown.y) < ::GetSystemMetrics(SM_CYDRAG))
			return;
		m_bDragged = TRUE;
		m_bClickOnLink = FALSE;
		SelectAnnot(-1, -1);
	}

	// Scroll when dragging above or below the window
	CRect rcClient;
	GetClientRect(&rcClient);
	if (point.y < rcClient.top)
		OnScrollBy(CSize(0, point.y - rcClient.top));
	else if (point.y > rcClient.bottom)
		OnScrollBy(CSize(0, point.y - rcClient.bottom));

	const TextPos pos = HitTestText(point + GetScrollPosition(), TRUE);
	if (!pos.IsValid())
		return;
	if (!m_selAnchor.IsValid())
		m_selAnchor = pos;
	if (!m_selFocus.IsValid() || pos.nPage != m_selFocus.nPage || pos.nChar != m_selFocus.nChar)
	{
		m_selFocus = pos;
		Invalidate();
	}
}

void CRibbonPDFView::OnLButtonUp(UINT nFlags, CPoint point)
{
	CScrollView::OnLButtonUp(nFlags, point);
	StopPanning();

	if (m_bMovingText)
	{
		// Releasing the capture resets the drag state, so take it first
		const BOOL bDragged = m_bTextDragged;
		const CSize sizeMove = m_sizeTextMove;
		ReleaseCapture();

		// The distance in page space: the view may be zoomed and rotated
		FS_POINTF ptFrom, ptTo;
		const CPoint ptScroll = m_ptDown + GetScrollPosition();
		if (bDragged && sizeMove != CSize(0, 0) && m_nSelTextPage >= 0
			&& ScrollToPagePoint(m_nSelTextPage, ptScroll, ptFrom) && ScrollToPagePoint(m_nSelTextPage, ptScroll + sizeMove, ptTo))
			GetDocument()->MoveTextBlock(m_nSelTextPage, m_nSelTextId, ptTo.x - ptFrom.x, ptTo.y - ptFrom.y);
		return;
	}
	if (!m_bTracking)
		return;

	const BOOL bClick = !m_bDragged;
	const BOOL bLink = m_bClickOnLink;
	m_bTracking = FALSE;
	m_bClickOnLink = FALSE;
	ReleaseCapture();

	if (bClick && bLink)
		HitTestLink(point + GetScrollPosition(), TRUE);
}

void CRibbonPDFView::OnLButtonDblClk(UINT nFlags, CPoint point)
{
	CScrollView::OnLButtonDblClk(nFlags, point);
	if (!HasPages() || m_bNoteMode || m_bTextMode)
		return;

	const CPoint ptScroll = point + GetScrollPosition();
	const int nPage = PageFromPoint(ptScroll);
	FS_POINTF pt;
	if (nPage < 0 || !ScrollToPagePoint(nPage, ptScroll, pt))
		return;

	// Double-clicking a comment or added text opens it
	const int nAnnot = GetDocument()->HitTestAnnot(nPage, pt);
	if (nAnnot >= 0)
	{
		EditNote(nPage, nAnnot);
		return;
	}
	int nTextPage = -1;
	const int nTextId = HitTestTextBlock(ptScroll, nTextPage);
	if (nTextId >= 0)
	{
		EditTextBlock(nTextPage, nTextId);
		return;
	}

	// Double-clicking text selects a word
	const TextPos pos = HitTestText(ptScroll, FALSE);
	FPDF_TEXTPAGE textPage = pos.IsValid() ? GetDocument()->GetTextPage(pos.nPage) : nullptr;
	if (textPage == nullptr)
		return;

	const int nChars = FPDFText_CountChars(textPage);
	int nStart = pos.nChar, nEnd = pos.nChar;
	if (IsWordChar(FPDFText_GetUnicode(textPage, pos.nChar)))
	{
		while (nStart > 0 && IsWordChar(FPDFText_GetUnicode(textPage, nStart - 1)))
			nStart--;
		while (nEnd < nChars - 1 && IsWordChar(FPDFText_GetUnicode(textPage, nEnd + 1)))
			nEnd++;
	}
	m_selAnchor.nPage = m_selFocus.nPage = pos.nPage;
	m_selAnchor.nChar = nStart;
	m_selFocus.nChar = nEnd;
	Invalidate();
}

void CRibbonPDFView::OnCaptureChanged(CWnd* pWnd)
{
	m_bTracking = FALSE;
	m_bPanning = FALSE;
	if (m_bMovingText)
	{
		m_bMovingText = m_bTextDragged = FALSE;
		m_sizeTextMove = CSize(0, 0);
		Invalidate();
	}
	CScrollView::OnCaptureChanged(pWnd);
}

BOOL CRibbonPDFView::OnSetCursor(CWnd* pWnd, UINT nHitTest, UINT message)
{
	if (nHitTest != HTCLIENT || !HasPages())
		return CScrollView::OnSetCursor(pWnd, nHitTest, message);

	CPoint point;
	::GetCursorPos(&point);
	ScreenToClient(&point);
	const CPoint ptScroll = point + GetScrollPosition();

	LPCTSTR lpszCursor = IDC_ARROW;
	int nTextPage = -1;
	if (m_bPanning)
	{
		lpszCursor = IDC_SIZEALL;
	}
	else if (m_bNoteMode || m_bTextMode)
	{
		if (PageFromPoint(ptScroll) >= 0)
			lpszCursor = IDC_CROSS;
	}
	else if (m_bTracking && m_bDragged)
	{
		lpszCursor = IDC_IBEAM;
	}
	else if (HitTestTextBlock(ptScroll, nTextPage) >= 0)
	{
		lpszCursor = IDC_SIZEALL;   // added text can be dragged
	}
	else if (HitTestLink(ptScroll, FALSE))
	{
		lpszCursor = IDC_HAND;
	}
	else if (HitTestText(ptScroll, FALSE).IsValid())
	{
		lpszCursor = IDC_IBEAM;
	}

	::SetCursor(::LoadCursor(nullptr, lpszCursor));
	return TRUE;
}
