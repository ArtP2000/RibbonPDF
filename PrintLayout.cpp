// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// PrintLayout.cpp : implementation of CPrintOptions, CPrintLayout and the "Layout" page
//

#include "pch.h"
#include "framework.h"
#include "Resource.h"
#include "PrintLayout.h"

#include <algorithm>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

namespace
{
	const int kPagesPerSheet[] = { 2, 4, 6, 9, 16 };
	// Columns and rows for each choice above, for landscape sheets; portrait sheets swap them
	const int kGrid[][2] = { { 2, 1 }, { 2, 2 }, { 3, 2 }, { 3, 3 }, { 4, 4 } };

	// Space between the pages of a sheet and between booklet copies, as a fraction of the sheet
	const int kGapDivisor = 40;

	int GridIndex(int nPagesPerSheet)
	{
		for (int i = 0; i < _countof(kPagesPerSheet); i++)
		{
			if (kPagesPerSheet[i] == nPagesPerSheet)
				return i;
		}
		return 1;   // 4
	}
}


// CPrintOptions

CPrintOptions::CPrintOptions()
	: nLayout(kSingle)
	, bFit(TRUE)
	, nPagesPerSheet(4)
	, bVerticalOrder(FALSE)
	, bBorders(FALSE)
	, nBookletsPerSheet(1)
	, nDuplex(kOneSided)
	, bReverseBacks(FALSE)
{
}

const int* CPrintOptions::GetPagesPerSheetChoices(int& nCount)
{
	nCount = _countof(kPagesPerSheet);
	return kPagesPerSheet;
}

void CPrintOptions::Load(CWinApp* pApp, LPCTSTR lpszSection)
{
	nLayout = pApp->GetProfileInt(lpszSection, _T("PrintLayout"), kSingle);
	if (nLayout < kSingle || nLayout > kBooklet)
		nLayout = kSingle;
	bFit = pApp->GetProfileInt(lpszSection, _T("PrintFit"), TRUE) != 0;
	nPagesPerSheet = kPagesPerSheet[GridIndex(pApp->GetProfileInt(lpszSection, _T("PrintPagesPerSheet"), 4))];
	bVerticalOrder = pApp->GetProfileInt(lpszSection, _T("PrintVerticalOrder"), FALSE) != 0;
	bBorders = pApp->GetProfileInt(lpszSection, _T("PrintBorders"), FALSE) != 0;
	nBookletsPerSheet = (pApp->GetProfileInt(lpszSection, _T("PrintBookletsPerSheet"), 1) == 2) ? 2 : 1;
	nDuplex = pApp->GetProfileInt(lpszSection, _T("PrintDuplex"), kOneSided);
	if (nDuplex < kOneSided || nDuplex > kShortEdge)
		nDuplex = kOneSided;
	bReverseBacks = pApp->GetProfileInt(lpszSection, _T("PrintReverseBacks"), FALSE) != 0;
}

void CPrintOptions::Save(CWinApp* pApp, LPCTSTR lpszSection) const
{
	pApp->WriteProfileInt(lpszSection, _T("PrintLayout"), nLayout);
	pApp->WriteProfileInt(lpszSection, _T("PrintFit"), bFit);
	pApp->WriteProfileInt(lpszSection, _T("PrintPagesPerSheet"), nPagesPerSheet);
	pApp->WriteProfileInt(lpszSection, _T("PrintVerticalOrder"), bVerticalOrder);
	pApp->WriteProfileInt(lpszSection, _T("PrintBorders"), bBorders);
	pApp->WriteProfileInt(lpszSection, _T("PrintBookletsPerSheet"), nBookletsPerSheet);
	pApp->WriteProfileInt(lpszSection, _T("PrintDuplex"), nDuplex);
	pApp->WriteProfileInt(lpszSection, _T("PrintReverseBacks"), bReverseBacks);
}


// CPrintLayout

CPrintLayout::CPrintLayout()
	: m_sizePage(612, 792)
{
}

void CPrintLayout::Init(const CPrintOptions& options, const std::vector<int>& pages, const CSize& sizePage)
{
	m_options = options;
	m_pages = pages;
	m_sizePage = CSize((std::max)(1L, sizePage.cx), (std::max)(1L, sizePage.cy));

	// A booklet is made of sheets folded in half: four pages each, the last ones blank if needed
	if (m_options.nLayout == CPrintOptions::kBooklet)
	{
		while (m_pages.size() % 4 != 0)
			m_pages.push_back(-1);
	}
}

int CPrintLayout::GetSideCount() const
{
	const int nPages = static_cast<int>(m_pages.size());
	switch (m_options.nLayout)
	{
	case CPrintOptions::kMultiple:
		return (nPages + m_options.nPagesPerSheet - 1) / m_options.nPagesPerSheet;
	case CPrintOptions::kBooklet:
		return nPages / 2;     // two sides per four pages
	default:
		return nPages;
	}
}

BOOL CPrintLayout::IsTwoSided() const
{
	return m_options.nLayout == CPrintOptions::kBooklet || m_options.nDuplex != CPrintOptions::kOneSided;
}

// A booklet spread (two pages side by side) is turned a quarter if it fits the sheet better
// that way, e.g. a single booklet on portrait paper
BOOL CPrintLayout::IsBookletTurned(const CRect& rcArea) const
{
	const double cx = rcArea.Width(), cy = rcArea.Height();
	const double pw = m_sizePage.cx, ph = m_sizePage.cy;
	const int nCopies = m_options.nBookletsPerSheet;
	const double dStraight = (std::min)(cx / 2 / pw, cy / nCopies / ph);
	const double dTurned = (std::min)(cx / nCopies / ph, cy / 2 / pw);
	return dTurned > dStraight * 1.01;
}

short CPrintLayout::GetDuplexMode(const CRect& rcArea) const
{
	if (!IsTwoSided())
		return DMDUP_SIMPLEX;

	if (m_options.nLayout == CPrintOptions::kBooklet)
	{
		// The sheet has to turn over around the fold line's perpendicular, so that the back
		// of each page is the next one. Long edge = the vertical side of portrait paper.
		const BOOL bPortrait = rcArea.Height() >= rcArea.Width();
		const BOOL bFlipAroundVertical = !IsBookletTurned(rcArea);
		return (bFlipAroundVertical == bPortrait) ? DMDUP_VERTICAL : DMDUP_HORIZONTAL;
	}
	return (m_options.nDuplex == CPrintOptions::kShortEdge) ? DMDUP_HORIZONTAL : DMDUP_VERTICAL;
}

void CPrintLayout::GetCells(int nSide, const CRect& rcArea, std::vector<CPrintCell>& cells) const
{
	cells.clear();
	const int nPages = static_cast<int>(m_pages.size());
	const int nGap = (std::min)(rcArea.Width(), rcArea.Height()) / kGapDivisor;

	switch (m_options.nLayout)
	{
	case CPrintOptions::kMultiple:
	{
		int nCols = kGrid[GridIndex(m_options.nPagesPerSheet)][0];
		int nRows = kGrid[GridIndex(m_options.nPagesPerSheet)][1];
		if (rcArea.Height() > rcArea.Width())
			std::swap(nCols, nRows);

		for (int i = 0; i < m_options.nPagesPerSheet; i++)
		{
			const int nIndex = nSide * m_options.nPagesPerSheet + i;
			if (nIndex >= nPages)
				break;
			const int nCol = m_options.bVerticalOrder ? i / nRows : i % nCols;
			const int nRow = m_options.bVerticalOrder ? i % nRows : i / nCols;
			CRect rcCell(rcArea.left + MulDiv(rcArea.Width(), nCol, nCols), rcArea.top + MulDiv(rcArea.Height(), nRow, nRows),
				rcArea.left + MulDiv(rcArea.Width(), nCol + 1, nCols), rcArea.top + MulDiv(rcArea.Height(), nRow + 1, nRows));
			rcCell.DeflateRect(nGap / 2, nGap / 2);
			const CPrintCell cell = { m_pages[nIndex], rcCell, -1, 0 };
			cells.push_back(cell);
		}
		break;
	}

	case CPrintOptions::kBooklet:
	{
		// Sheet n (from the outside in): the front shows the pages last-2n | 1+2n, the back
		// 2+2n | last-1-2n (0-based: the first page is 0). Each copy of the spread gets its
		// own part of the sheet; the two pages of a spread meet at the fold.
		const int nSheet = nSide / 2;
		const BOOL bFront = (nSide % 2) == 0;
		const int nLeft = bFront ? nPages - 1 - 2 * nSheet : 2 * nSheet + 1;
		const int nRight = bFront ? 2 * nSheet : nPages - 2 - 2 * nSheet;
		if (nLeft < 0 || nRight < 0 || nLeft >= nPages || nRight >= nPages)
			break;

		const int nCopies = m_options.nBookletsPerSheet;
		const BOOL bTurned = IsBookletTurned(rcArea);
		for (int j = 0; j < nCopies; j++)
		{
			CRect rcSpread = bTurned
				? CRect(rcArea.left + MulDiv(rcArea.Width(), j, nCopies), rcArea.top,
					rcArea.left + MulDiv(rcArea.Width(), j + 1, nCopies), rcArea.bottom)
				: CRect(rcArea.left, rcArea.top + MulDiv(rcArea.Height(), j, nCopies),
					rcArea.right, rcArea.top + MulDiv(rcArea.Height(), j + 1, nCopies));
			if (nCopies > 1)
				rcSpread.DeflateRect(nGap / 2, nGap / 2);

			// Turned a quarter clockwise, the left page of the spread is at the top
			CRect rcFirst = rcSpread, rcSecond = rcSpread;
			if (bTurned)
				rcFirst.bottom = rcSecond.top = rcSpread.top + rcSpread.Height() / 2;
			else
				rcFirst.right = rcSecond.left = rcSpread.left + rcSpread.Width() / 2;
			const int nRotation = bTurned ? 1 : 0;
			const CPrintCell first = { m_pages[nLeft], rcFirst, nRotation, 1 };
			const CPrintCell second = { m_pages[nRight], rcSecond, nRotation, -1 };
			cells.push_back(first);
			cells.push_back(second);
		}
		break;
	}

	default:
		if (nSide >= 0 && nSide < nPages)
		{
			const CPrintCell cell = { m_pages[nSide], rcArea, -1, 0 };
			cells.push_back(cell);
		}
		break;
	}
}


// The "Layout" page

namespace
{
	// Combo box items come from one string resource, separated by '\n'
	void FillCombo(HWND hDlg, int nID, UINT nIDItems)
	{
		CString strItems;
		VERIFY(strItems.LoadString(nIDItems));
		int nPos = 0;
		for (CString strItem = strItems.Tokenize(_T("\n"), nPos); nPos >= 0; strItem = strItems.Tokenize(_T("\n"), nPos))
			::SendDlgItemMessage(hDlg, nID, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(static_cast<LPCTSTR>(strItem)));
	}

	int GetComboSel(HWND hDlg, int nID)
	{
		return static_cast<int>(::SendDlgItemMessage(hDlg, nID, CB_GETCURSEL, 0, 0));
	}

	void EnableItems(HWND hDlg, const int* pIDs, int nCount, BOOL bEnable)
	{
		for (int i = 0; i < nCount; i++)
			::EnableWindow(::GetDlgItem(hDlg, pIDs[i]), bEnable);
	}

	// Only the controls of the chosen layout are enabled
	void UpdateLayoutControls(HWND hDlg, const CPrintOptions* pOptions)
	{
		const int single[] = { IDC_PL_SCALE };
		const int multiple[] = { IDC_PL_PERSHEET_LABEL, IDC_PL_PERSHEET, IDC_PL_ORDER_LABEL, IDC_PL_ORDER, IDC_PL_BORDERS };
		const int booklet[] = { IDC_PL_BOOKLETS_LABEL, IDC_PL_BOOKLETS };
		EnableItems(hDlg, single, _countof(single), pOptions->nLayout == CPrintOptions::kSingle);
		EnableItems(hDlg, multiple, _countof(multiple), pOptions->nLayout == CPrintOptions::kMultiple);
		EnableItems(hDlg, booklet, _countof(booklet), pOptions->nLayout == CPrintOptions::kBooklet);

		// Booklets are always two-sided and choose the edge themselves
		::EnableWindow(::GetDlgItem(hDlg, IDC_PL_DUPLEX), pOptions->nLayout != CPrintOptions::kBooklet);
		::EnableWindow(::GetDlgItem(hDlg, IDC_PL_REVERSE),
			pOptions->nLayout == CPrintOptions::kBooklet || pOptions->nDuplex != CPrintOptions::kOneSided);
	}

	void ReadLayoutControls(HWND hDlg, CPrintOptions* pOptions)
	{
		if (::IsDlgButtonChecked(hDlg, IDC_PL_MULTIPLE) == BST_CHECKED)
			pOptions->nLayout = CPrintOptions::kMultiple;
		else if (::IsDlgButtonChecked(hDlg, IDC_PL_BOOKLET) == BST_CHECKED)
			pOptions->nLayout = CPrintOptions::kBooklet;
		else
			pOptions->nLayout = CPrintOptions::kSingle;

		pOptions->bFit = GetComboSel(hDlg, IDC_PL_SCALE) != 1;
		const int nPerSheet = GetComboSel(hDlg, IDC_PL_PERSHEET);
		if (nPerSheet >= 0 && nPerSheet < _countof(kPagesPerSheet))
			pOptions->nPagesPerSheet = kPagesPerSheet[nPerSheet];
		pOptions->bVerticalOrder = GetComboSel(hDlg, IDC_PL_ORDER) == 1;
		pOptions->bBorders = ::IsDlgButtonChecked(hDlg, IDC_PL_BORDERS) == BST_CHECKED;
		pOptions->nBookletsPerSheet = (GetComboSel(hDlg, IDC_PL_BOOKLETS) == 1) ? 2 : 1;
		const int nDuplex = GetComboSel(hDlg, IDC_PL_DUPLEX);
		pOptions->nDuplex = (nDuplex >= CPrintOptions::kOneSided && nDuplex <= CPrintOptions::kShortEdge) ? nDuplex : CPrintOptions::kOneSided;
		pOptions->bReverseBacks = ::IsDlgButtonChecked(hDlg, IDC_PL_REVERSE) == BST_CHECKED;
	}

	INT_PTR CALLBACK LayoutPageProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
	{
		CPrintOptions* pOptions = reinterpret_cast<CPrintOptions*>(::GetWindowLongPtr(hDlg, DWLP_USER));
		switch (uMsg)
		{
		case WM_INITDIALOG:
		{
			pOptions = reinterpret_cast<CPrintOptions*>(reinterpret_cast<PROPSHEETPAGE*>(lParam)->lParam);
			::SetWindowLongPtr(hDlg, DWLP_USER, reinterpret_cast<LONG_PTR>(pOptions));

			FillCombo(hDlg, IDC_PL_SCALE, IDS_PL_SCALE_ITEMS);
			FillCombo(hDlg, IDC_PL_ORDER, IDS_PL_ORDER_ITEMS);
			FillCombo(hDlg, IDC_PL_DUPLEX, IDS_PL_DUPLEX_ITEMS);
			for (int nPerSheet : kPagesPerSheet)
			{
				CString strItem;
				strItem.Format(_T("%d"), nPerSheet);
				::SendDlgItemMessage(hDlg, IDC_PL_PERSHEET, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(static_cast<LPCTSTR>(strItem)));
			}
			::SendDlgItemMessage(hDlg, IDC_PL_BOOKLETS, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(_T("1")));
			::SendDlgItemMessage(hDlg, IDC_PL_BOOKLETS, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(_T("2")));

			::CheckRadioButton(hDlg, IDC_PL_SINGLE, IDC_PL_BOOKLET, IDC_PL_SINGLE + pOptions->nLayout);
			::SendDlgItemMessage(hDlg, IDC_PL_SCALE, CB_SETCURSEL, pOptions->bFit ? 0 : 1, 0);
			::SendDlgItemMessage(hDlg, IDC_PL_PERSHEET, CB_SETCURSEL, GridIndex(pOptions->nPagesPerSheet), 0);
			::SendDlgItemMessage(hDlg, IDC_PL_ORDER, CB_SETCURSEL, pOptions->bVerticalOrder ? 1 : 0, 0);
			::CheckDlgButton(hDlg, IDC_PL_BORDERS, pOptions->bBorders ? BST_CHECKED : BST_UNCHECKED);
			::SendDlgItemMessage(hDlg, IDC_PL_BOOKLETS, CB_SETCURSEL, pOptions->nBookletsPerSheet - 1, 0);
			::SendDlgItemMessage(hDlg, IDC_PL_DUPLEX, CB_SETCURSEL, pOptions->nDuplex, 0);
			::CheckDlgButton(hDlg, IDC_PL_REVERSE, pOptions->bReverseBacks ? BST_CHECKED : BST_UNCHECKED);
			UpdateLayoutControls(hDlg, pOptions);
			return TRUE;
		}

		case WM_COMMAND:
			// Every change goes into the options at once: there is no "apply" for added pages
			if (pOptions != nullptr && (HIWORD(wParam) == BN_CLICKED || HIWORD(wParam) == CBN_SELCHANGE))
			{
				// The disabled controls between the radios stop the automatic group walk,
				// so an old choice would stay checked
				if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) >= IDC_PL_SINGLE && LOWORD(wParam) <= IDC_PL_BOOKLET)
					::CheckRadioButton(hDlg, IDC_PL_SINGLE, IDC_PL_BOOKLET, LOWORD(wParam));
				ReadLayoutControls(hDlg, pOptions);
				UpdateLayoutControls(hDlg, pOptions);
			}
			break;
		}
		return FALSE;
	}
}

HPROPSHEETPAGE CreatePrintLayoutPage(CPrintOptions* pOptions)
{
	PROPSHEETPAGE psp = {};
	psp.dwSize = sizeof(psp);
	psp.dwFlags = PSP_DEFAULT;
	psp.hInstance = AfxGetResourceHandle();     // the page is translated with the program
	psp.pszTemplate = MAKEINTRESOURCE(IDD_PRINT_LAYOUT);
	psp.pfnDlgProc = LayoutPageProc;
	psp.lParam = reinterpret_cast<LPARAM>(pOptions);
	return ::CreatePropertySheetPage(&psp);
}
