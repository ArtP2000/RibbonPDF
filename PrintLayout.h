// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// PrintLayout.h : how document pages are arranged on printed sheets (one or several pages
// per sheet, booklets, two-sided printing) and the "Layout" page of the print dialog
//

#pragma once

#include <vector>


// The printing options, kept in the settings
struct CPrintOptions
{
	enum Layout { kSingle = 0, kMultiple = 1, kBooklet = 2 };
	enum Duplex { kOneSided = 0, kLongEdge = 1, kShortEdge = 2 };

	int nLayout;            // Layout
	BOOL bFit;              // kSingle: fit pages to the paper, or print them at their real size
	int nPagesPerSheet;     // kMultiple: one of GetPagesPerSheetChoices()
	BOOL bVerticalOrder;    // kMultiple: down the columns instead of along the rows
	BOOL bBorders;          // kMultiple: a frame around every page
	int nBookletsPerSheet;  // kBooklet: 1 or 2 (two copies, to be cut apart)
	int nDuplex;            // Duplex; booklets are always two-sided
	BOOL bReverseBacks;     // turning the sheets over by hand: back sides in reverse order

	CPrintOptions();
	void Load(CWinApp* pApp, LPCTSTR lpszSection);
	void Save(CWinApp* pApp, LPCTSTR lpszSection) const;

	static const int* GetPagesPerSheetChoices(int& nCount);
};


// A document page on a side of a sheet
struct CPrintCell
{
	int nPage;              // document page, or -1: nothing (blank booklet page)
	CRect rcCell;           // in printer coordinates
	int nRotation;          // quarter turns clockwise, or -1: turn the page if that fits it better
	int nAlign;             // 0: centered; booklets: -1 towards the top left, 1 towards the bottom right
};


// Which document pages go where. Sides are numbered from 0; when printing on both sides,
// even sides are fronts and odd sides are the backs of the same sheets.
class CPrintLayout
{
public:
	CPrintLayout();

	// pages: the document pages to print, in order; sizePage: a typical page, in points
	void Init(const CPrintOptions& options, const std::vector<int>& pages, const CSize& sizePage);

	const CPrintOptions& GetOptions() const { return m_options; }
	int GetSideCount() const;
	BOOL IsTwoSided() const;
	void GetCells(int nSide, const CRect& rcArea, std::vector<CPrintCell>& cells) const;

	// DMDUP_SIMPLEX, DMDUP_VERTICAL (flip on the long edge) or DMDUP_HORIZONTAL (short edge).
	// Booklets choose the edge so that the back sides come out right.
	short GetDuplexMode(const CRect& rcArea) const;

protected:
	BOOL IsBookletTurned(const CRect& rcArea) const;

	CPrintOptions m_options;
	std::vector<int> m_pages;   // booklets: padded with -1 to a multiple of 4
	CSize m_sizePage;
};


// The "Layout" page added to the Windows print dialog (PrintDlgEx). It changes *pOptions
// directly; the caller keeps a copy to restore when the dialog is cancelled.
HPROPSHEETPAGE CreatePrintLayoutPage(CPrintOptions* pOptions);
