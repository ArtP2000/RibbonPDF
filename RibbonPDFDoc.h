// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// RibbonPDFDoc.h : interface of the CRibbonPDFDoc class
//

#pragma once

#include <fpdfview.h>
#include <fpdf_annot.h>
#include <fpdf_formfill.h>
#include <fpdf_text.h>
#include <cpp/fpdf_scopers.h>

#include <list>
#include <map>
#include <memory>
#include <utility>
#include <vector>

class CPageRender;


class CRibbonPDFDoc : public CDocument
{
protected: // create from serialization only
	CRibbonPDFDoc() noexcept;
	DECLARE_DYNCREATE(CRibbonPDFDoc)

// Attributes
public:
	// UpdateAllViews() hint sent when a page changes (its annotations were edited):
	// lHint = kHintPageChanged + page index
	static const LPARAM kHintPageChanged = 0x10000;

	BOOL IsLoaded() const { return m_pdfDoc != nullptr; }
	FPDF_DOCUMENT GetHandle() const { return m_pdfDoc.get(); }
	FPDF_FORMHANDLE GetFormHandle() const { return m_formHandle.get(); }
	int GetPageCount() const { return static_cast<int>(m_pageSizes.size()); }
	// Page size in points (1/72 inch), with the page's own /Rotate applied
	const FS_SIZEF& GetPageSize(int nPage) const { return m_pageSizes[nPage]; }
	// The page's own number from the document ("iii", "A-5"); empty if it has none
	// or if it is just the page number
	CString GetPageLabel(int nPage) const;
	// The page whose label is strText (ignoring case), or -1
	int FindPageByLabel(const CString& strText) const;

	// Permissions granted by the document's security settings
	BOOL CanPrint() const { return IsLoaded() && (m_dwPermissions & 0x04) != 0; }
	BOOL CanCopy() const { return IsLoaded() && (m_dwPermissions & 0x10) != 0; }
	BOOL CanAnnotate() const { return IsLoaded() && (m_dwPermissions & 0x20) != 0; }
	BOOL CanEditContent() const { return IsLoaded() && (m_dwPermissions & 0x08) != 0; }

	// Fonts for added text: system TrueType fonts, embedded into the document when used
	static int GetTextFontCount();
	static LPCTSTR GetTextFontName(int nFont);

	struct TextStyle
	{
		int nFont;              // index of GetTextFontName()
		float fSize;            // in points
		COLORREF color;
	};

// Operations
public:
	// Page objects are cached and owned by the document; a returned handle stays valid
	// only until the next call of any of these functions for another page.
	FPDF_PAGE GetPage(int nPage);
	FPDF_TEXTPAGE GetTextPage(int nPage);
	FPDF_PAGELINK GetWebLinks(int nPage);  // URLs written as plain text

	// Progressive renders (CPageRender) in progress. Their pages stay loaded and must not be
	// rendered in any other way until the render finishes or is cancelled.
	void RegisterRender(CPageRender* pRender);
	void UnregisterRender(CPageRender* pRender);
	BOOL IsPageRendering(int nPage) const;
	void CancelRenders(int nPage = -1);     // -1: all pages

	// Annotations. Coordinates are in PDF page space (points, origin at the bottom left).
	BOOL AddTextMarkup(int nPage, FPDF_ANNOTATION_SUBTYPE subtype, const std::vector<FS_RECTF>& rects);
	BOOL AddNote(int nPage, const FS_POINTF& pt, const CString& strText);
	int HitTestAnnot(int nPage, const FS_POINTF& pt);  // index of the topmost comment or -1
	BOOL GetAnnotRect(int nPage, int nIndex, FS_RECTF& rect);
	CString GetAnnotString(int nPage, int nIndex, LPCSTR lpszKey);
	BOOL SetAnnotContents(int nPage, int nIndex, const CString& strText);
	BOOL DeleteAnnot(int nPage, int nIndex);

	// Text added with "Add Text": written into the page content (not a comment), so every
	// viewer shows and prints it. A block of lines is a group of text objects tagged with
	// marked content "RibbonPDFText" and an Id unique on the page, so it can still be edited
	// after the saved copy is opened again. Lines are separated by "\r\n".
	int AddTextBlock(int nPage, const FS_POINTF& ptTopLeft, const CString& strText, const TextStyle& style);  // the Id or -1
	int HitTestTextBlock(int nPage, const FS_POINTF& pt);    // the Id of the topmost block or -1
	BOOL GetTextBlockRect(int nPage, int nId, FS_RECTF& rect);
	BOOL GetTextBlock(int nPage, int nId, CString& strText, TextStyle& style);
	BOOL ChangeTextBlock(int nPage, int nId, const CString& strText, const TextStyle& style);
	BOOL MoveTextBlock(int nPage, int nId, float dx, float dy);
	BOOL DeleteTextBlock(int nPage, int nId);

// Overrides
public:
	virtual BOOL OnOpenDocument(LPCTSTR lpszPathName);
	virtual BOOL OnSaveDocument(LPCTSTR lpszPathName);
	virtual void DeleteContents();
protected:
	virtual BOOL DoSave(LPCTSTR lpszPathName, BOOL bReplace = TRUE);
	virtual BOOL DoFileSave();

// Implementation
public:
	virtual ~CRibbonPDFDoc();
#ifdef _DEBUG
	virtual void AssertValid() const;
	virtual void Dump(CDumpContext& dc) const;
#endif

protected:
	// The opened file and the PDFium accessor reading from it. PDFium reads the file
	// lazily, so both must outlive the FPDF_DOCUMENT.
	struct FileSource
	{
		CFile file;
		FPDF_FILEACCESS access;
	};

	// A loaded page with the objects that depend on it. The destructor closes them
	// in the order PDFium requires.
	struct CachedPage
	{
		CachedPage(int nPageIndex, FPDF_FORMHANDLE hFormHandle, FPDF_PAGE hPage);
		~CachedPage();
		CachedPage(const CachedPage&) = delete;
		CachedPage& operator=(const CachedPage&) = delete;

		int nPage;
		FPDF_FORMHANDLE hForm;
		ScopedFPDFPage page;
		ScopedFPDFTextPage textPage;
		ScopedFPDFPageLink webLinks;
	};

	static int GetBlock(void* param, unsigned long position, unsigned char* pBuf, unsigned long size);

	// A block of added text as found on a page
	struct TextBlock
	{
		int nId;
		FS_RECTF rect;          // bounds in page space; top > bottom
	};

	CachedPage* FindOrLoadPage(int nPage);
	const std::vector<TextBlock>& GetTextBlocks(int nPage);
	void GetTextBlockObjects(FPDF_PAGE page, int nId, std::vector<FPDF_PAGEOBJECT>& objects);
	FPDF_FONT GetTextFont(int nFont);
	BOOL InsertTextLines(FPDF_PAGE page, int nId, const FS_POINTF& ptTopLeft, double dAngle,
		const CString& strText, const TextStyle& style);
	BOOL FinishPageEdit(int nPage, FPDF_PAGE page);
	ScopedFPDFAnnotation OpenAnnot(int nPage, int nIndex);
	void SetAnnotAuthorAndDate(FPDF_ANNOTATION annot);
	void OnPageChanged(int nPage);
	BOOL IsSourceFile(LPCTSTR lpszPathName) const;

	// Declaration order matters: members are destroyed bottom-up, so pages are closed
	// before the form environment, the form environment before the document, and the
	// document before the file.
	std::unique_ptr<FileSource> m_pSource;
	ScopedFPDFDocument m_pdfDoc;
	FPDF_FORMFILLINFO m_formInfo;
	ScopedFPDFFormHandle m_formHandle;
	unsigned long m_dwPermissions;
	std::vector<FS_SIZEF> m_pageSizes;
	std::vector<CString> m_pageLabels;  // empty if the document has no page labels
	std::list<CachedPage> m_pageCache;  // most recently used first
	std::vector<CPageRender*> m_renders;
	std::map<int, FPDF_FONT> m_textFonts;                   // fonts loaded for added text, by index
	std::map<int, std::vector<TextBlock>> m_textBlocks;     // pages already searched for added text

// Generated message map functions
protected:
	afx_msg void OnUpdateFileSaveAs(CCmdUI* pCmdUI);
	DECLARE_MESSAGE_MAP()
};
