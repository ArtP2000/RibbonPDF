// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// RibbonPDFDoc.cpp : implementation of the CRibbonPDFDoc class
//

#include "pch.h"
#include "framework.h"
#include "RibbonPDF.h"

#include "RibbonPDFDoc.h"
#include "PageRender.h"
#include "PasswordDlg.h"

#include <fpdf_doc.h>
#include <fpdf_edit.h>
#include <fpdf_save.h>

#include <algorithm>
#include <atlconv.h>
#include <cmath>
#include <shlobj.h>
#include <shlwapi.h>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

namespace
{
	// Enough to cover all pages visible at once at small zoom levels
	const size_t kMaxCachedPages = 32;

	// Default page size (US Letter) for pages whose size cannot be read
	const FS_SIZEF kDefaultPageSize = { 612.0f, 792.0f };

	// Size of a new note icon, in points
	const float kNoteSize = 20.0f;

	// Added text: fonts with Cyrillic that every Windows since XP has, the marked content
	// that tags the text objects, and the line spacing
	struct TextFont
	{
		LPCTSTR pszName;
		LPCTSTR pszFile;        // in the Windows Fonts folder
	};
	const TextFont kTextFonts[] = {
		{ _T("Arial"), _T("arial.ttf") },
		{ _T("Times New Roman"), _T("times.ttf") },
		{ _T("Courier New"), _T("cour.ttf") },
		{ _T("Verdana"), _T("verdana.ttf") },
	};
	const char kTextMark[] = "RibbonPDFText";
	const char kTextMarkId[] = "Id";
	const char kTextMarkLine[] = "Line";
	const char kTextMarkFont[] = "Font";
	const float kLineSpacing = 1.2f;    // times the font size

	// Reads an integer parameter of the RibbonPDFText mark of a page object
	BOOL GetTextMarkParam(FPDF_PAGEOBJECT object, const char* pszKey, int& nValue)
	{
		const int nMarks = FPDFPageObj_CountMarks(object);
		for (int i = 0; i < nMarks; i++)
		{
			FPDF_PAGEOBJECTMARK mark = FPDFPageObj_GetMark(object, i);
			WCHAR szName[32] = {};
			unsigned long cbName = 0;
			if (mark != nullptr && FPDFPageObjMark_GetName(mark, reinterpret_cast<FPDF_WCHAR*>(szName), sizeof(szName), &cbName)
				&& cbName <= sizeof(szName) && CStringW(szName) == CStringW(kTextMark))
				return FPDFPageObjMark_GetParamIntValue(mark, pszKey, &nValue);
		}
		return FALSE;
	}

	FPDF_WIDESTRING ToWide(const CString& str)
	{
		return reinterpret_cast<FPDF_WIDESTRING>(static_cast<LPCWSTR>(str));
	}

	// Writes the output of FPDF_SaveAsCopy() to a CFile
	struct FileWriter : FPDF_FILEWRITE
	{
		explicit FileWriter(CFile* pTarget) : pFile(pTarget), bFailed(FALSE)
		{
			version = 1;
			WriteBlock = &FileWriter::Write;
		}

		static int Write(FPDF_FILEWRITE* pThis, const void* pData, unsigned long size)
		{
			FileWriter* pWriter = static_cast<FileWriter*>(pThis);
			try
			{
				pWriter->pFile->Write(pData, size);
				return 1;
			}
			catch (CException* e)
			{
				e->Delete();
				pWriter->bFailed = TRUE;
				return 0;
			}
		}

		CFile* pFile;
		BOOL bFailed;
	};

	BOOL GetFileId(HANDLE hFile, BY_HANDLE_FILE_INFORMATION& info)
	{
		return hFile != INVALID_HANDLE_VALUE && ::GetFileInformationByHandle(hFile, &info);
	}
}

// CRibbonPDFDoc::CachedPage

CRibbonPDFDoc::CachedPage::CachedPage(int nPageIndex, FPDF_FORMHANDLE hFormHandle, FPDF_PAGE hPage)
	: nPage(nPageIndex)
	, hForm(hFormHandle)
	, page(hPage)
{
	if (hForm != nullptr)
		FORM_OnAfterLoadPage(page.get(), hForm);
}

CRibbonPDFDoc::CachedPage::~CachedPage()
{
	webLinks.reset();
	textPage.reset();
	if (hForm != nullptr)
		FORM_OnBeforeClosePage(page.get(), hForm);
}

// CRibbonPDFDoc

IMPLEMENT_DYNCREATE(CRibbonPDFDoc, CDocument)

BEGIN_MESSAGE_MAP(CRibbonPDFDoc, CDocument)
	ON_UPDATE_COMMAND_UI(ID_FILE_SAVE_AS, &CRibbonPDFDoc::OnUpdateFileSaveAs)
END_MESSAGE_MAP()


// CRibbonPDFDoc construction/destruction

CRibbonPDFDoc::CRibbonPDFDoc() noexcept
	: m_formInfo()
	, m_dwPermissions(0)
{
}

CRibbonPDFDoc::~CRibbonPDFDoc()
{
	ASSERT(m_renders.empty());  // their owners (windows) are destroyed before the document
}

BOOL CRibbonPDFDoc::OnOpenDocument(LPCTSTR lpszPathName)
{
	// Load into locals first: if anything fails, the currently shown document stays intact
	auto pSource = std::make_unique<FileSource>();

	CFileException ex;
	if (!pSource->file.Open(lpszPathName, CFile::modeRead | CFile::shareDenyWrite | CFile::typeBinary, &ex))
	{
		ReportSaveLoadException(lpszPathName, &ex, FALSE, AFX_IDP_FAILED_TO_OPEN_DOC);
		return FALSE;
	}

	CString strMessage;
	const ULONGLONG nLength = pSource->file.GetLength();
	if (nLength > ULONG_MAX)  // FPDF_FILEACCESS only supports 32-bit file sizes
	{
		AfxFormatString1(strMessage, IDS_PDF_ERR_TOO_LARGE, lpszPathName);
		AfxMessageBox(strMessage, MB_ICONEXCLAMATION);
		return FALSE;
	}

	pSource->access.m_FileLen = static_cast<unsigned long>(nLength);
	pSource->access.m_GetBlock = &CRibbonPDFDoc::GetBlock;
	pSource->access.m_Param = &pSource->file;

	ScopedFPDFDocument pdfDoc(FPDF_LoadCustomDocument(&pSource->access, nullptr));

	BOOL bRetry = FALSE;
	while (!pdfDoc && FPDF_GetLastError() == FPDF_ERR_PASSWORD)
	{
		CPasswordDlg dlg(bRetry);
		if (dlg.DoModal() != IDOK)
			return FALSE;   // the user cancelled, nothing to report

		// PDFium expects the password in UTF-8
		pdfDoc.reset(FPDF_LoadCustomDocument(&pSource->access, CW2A(dlg.m_strPassword, CP_UTF8)));
		bRetry = TRUE;
	}

	if (!pdfDoc)
	{
		UINT nIDError;
		switch (FPDF_GetLastError())
		{
		case FPDF_ERR_FORMAT:
			nIDError = IDS_PDF_ERR_FORMAT;
			break;
		case FPDF_ERR_SECURITY:
			nIDError = IDS_PDF_ERR_SECURITY;
			break;
		default:
			nIDError = IDS_PDF_ERR_UNKNOWN;
			break;
		}
		AfxFormatString1(strMessage, nIDError, lpszPathName);
		AfxMessageBox(strMessage, MB_ICONEXCLAMATION);
		return FALSE;
	}

	const int nPages = (std::max)(FPDF_GetPageCount(pdfDoc.get()), 0);
	std::vector<FS_SIZEF> pageSizes(nPages);
	for (int i = 0; i < nPages; i++)
	{
		FS_SIZEF& size = pageSizes[i];
		if (!FPDF_GetPageSizeByIndexF(pdfDoc.get(), i, &size) || size.width <= 0 || size.height <= 0)
			size = kDefaultPageSize;
	}

	// Page labels that differ from the page numbers; kept only if there are any
	std::vector<CString> pageLabels(nPages);
	BOOL bHaveLabels = FALSE;
	for (int i = 0; i < nPages; i++)
	{
		// The length is in bytes and includes the terminating zero
		const unsigned long cbLabel = FPDF_GetPageLabel(pdfDoc.get(), i, nullptr, 0);
		if (cbLabel <= sizeof(WCHAR))
			continue;
		const int cchLabel = static_cast<int>(cbLabel / sizeof(WCHAR));
		CString& strLabel = pageLabels[i];
		FPDF_GetPageLabel(pdfDoc.get(), i, strLabel.GetBuffer(cchLabel), cbLabel);
		strLabel.ReleaseBuffer(cchLabel - 1);

		CString strNumber;
		strNumber.Format(_T("%d"), i + 1);
		if (strLabel == strNumber)
			strLabel.Empty();
		else
			bHaveLabels = TRUE;
	}
	if (!bHaveLabels)
		pageLabels.clear();

	DeleteContents();
	m_pSource = std::move(pSource);
	m_pdfDoc = std::move(pdfDoc);
	m_pageSizes = std::move(pageSizes);
	m_pageLabels = std::move(pageLabels);
	m_dwPermissions = FPDF_GetDocPermissions(m_pdfDoc.get());

	// The form environment draws form fields; this viewer only displays them, so none of
	// the optional callbacks are needed. PDFium keeps a pointer to m_formInfo.
	m_formInfo = FPDF_FORMFILLINFO();
	m_formInfo.version = 1;
	m_formHandle.reset(FPDFDOC_InitFormFillEnvironment(m_pdfDoc.get(), &m_formInfo));

	SetModifiedFlag(FALSE);
	return TRUE;
}

BOOL CRibbonPDFDoc::DoFileSave()
{
	// There is no plain "Save": the source file is in use, so always ask for a new name
	return DoSave(nullptr);
}

BOOL CRibbonPDFDoc::DoSave(LPCTSTR lpszPathName, BOOL bReplace)
{
	// Replaces CDocument::DoSave(), which deletes the target file when saving fails,
	// even if it is an existing file the user picked
	CString strNewName = lpszPathName;
	if (strNewName.IsEmpty())
	{
		// Suggest "<name> - annotated.pdf" next to the current file
		strNewName = m_strPathName;
		const int nDot = strNewName.ReverseFind(_T('.'));
		if (nDot > strNewName.ReverseFind(_T('\\')))
			strNewName.Truncate(nDot);
		CString strSuffix;
		VERIFY(strSuffix.LoadString(IDS_ANNOTATED_SUFFIX));
		strNewName += strSuffix + _T(".pdf");

		if (!AfxGetApp()->DoPromptFileName(strNewName, AFX_IDS_SAVEFILE,
				OFN_HIDEREADONLY | OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT, FALSE, GetDocTemplate()))
			return FALSE;
	}

	CWaitCursor wait;
	if (!OnSaveDocument(strNewName))
		return FALSE;

	if (bReplace)
		SetPathName(strNewName);
	return TRUE;
}

BOOL CRibbonPDFDoc::OnSaveDocument(LPCTSTR lpszPathName)
{
	if (!IsLoaded())
		return FALSE;

	if (IsSourceFile(lpszPathName))
	{
		AfxMessageBox(IDS_SAVE_SAME_FILE, MB_ICONEXCLAMATION);
		return FALSE;
	}

	CFile file;
	CFileException ex;
	if (!file.Open(lpszPathName, CFile::modeCreate | CFile::modeWrite | CFile::shareExclusive | CFile::typeBinary, &ex))
	{
		ReportSaveLoadException(lpszPathName, &ex, TRUE, AFX_IDP_INVALID_FILENAME);
		return FALSE;
	}

	if (m_formHandle)
		FORM_ForceToKillFocus(m_formHandle.get());

	// Saving reads every page object; renders in progress hold some of them. The views
	// start them again when they paint.
	CancelRenders();

	FileWriter writer(&file);
	BOOL bSaved = FPDF_SaveAsCopy(m_pdfDoc.get(), &writer, FPDF_NO_INCREMENTAL) && !writer.bFailed;
	UpdateAllViews(nullptr);    // repaint, which renders what was cancelled
	try
	{
		file.Close();
	}
	catch (CException* e)
	{
		e->Delete();
		bSaved = FALSE;
	}

	if (!bSaved)
	{
		::DeleteFile(lpszPathName);  // the file was created by us and is incomplete
		CString strMessage;
		AfxFormatString1(strMessage, IDS_SAVE_FAILED, lpszPathName);
		AfxMessageBox(strMessage, MB_ICONEXCLAMATION);
		return FALSE;
	}

	SetModifiedFlag(FALSE);
	return TRUE;
}

BOOL CRibbonPDFDoc::IsSourceFile(LPCTSTR lpszPathName) const
{
	if (!m_pSource)
		return FALSE;

	// Compare file identities rather than paths: different spellings, short names and
	// links can point to the same file
	BY_HANDLE_FILE_INFORMATION infoSource, infoTarget;
	if (!GetFileId(m_pSource->file.m_hFile, infoSource))
		return FALSE;

	HANDLE hTarget = ::CreateFile(lpszPathName, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	const BOOL bHaveTarget = GetFileId(hTarget, infoTarget);
	if (hTarget != INVALID_HANDLE_VALUE)
		::CloseHandle(hTarget);

	return bHaveTarget
		&& infoSource.dwVolumeSerialNumber == infoTarget.dwVolumeSerialNumber
		&& infoSource.nFileIndexHigh == infoTarget.nFileIndexHigh
		&& infoSource.nFileIndexLow == infoTarget.nFileIndexLow;
}

void CRibbonPDFDoc::DeleteContents()
{
	CancelRenders();
	m_pageCache.clear();
	m_pageSizes.clear();
	m_pageLabels.clear();
	m_textBlocks.clear();
	for (auto& font : m_textFonts)
		FPDFFont_Close(font.second);    // the text objects keep their own references
	m_textFonts.clear();
	m_formHandle.reset();
	m_pdfDoc.reset();
	m_pSource.reset();
	m_dwPermissions = 0;

	CDocument::DeleteContents();
}

CString CRibbonPDFDoc::GetPageLabel(int nPage) const
{
	return (nPage >= 0 && nPage < static_cast<int>(m_pageLabels.size())) ? m_pageLabels[nPage] : CString();
}

int CRibbonPDFDoc::FindPageByLabel(const CString& strText) const
{
	for (int i = 0; i < static_cast<int>(m_pageLabels.size()); i++)
	{
		if (!m_pageLabels[i].IsEmpty() && m_pageLabels[i].CompareNoCase(strText) == 0)
			return i;
	}
	return -1;
}

// CRibbonPDFDoc progressive renders

void CRibbonPDFDoc::RegisterRender(CPageRender* pRender)
{
	m_renders.push_back(pRender);
}

void CRibbonPDFDoc::UnregisterRender(CPageRender* pRender)
{
	m_renders.erase(std::remove(m_renders.begin(), m_renders.end(), pRender), m_renders.end());
}

BOOL CRibbonPDFDoc::IsPageRendering(int nPage) const
{
	return std::any_of(m_renders.begin(), m_renders.end(),
		[nPage](const CPageRender* pRender) { return pRender->GetPage() == nPage; });
}

void CRibbonPDFDoc::CancelRenders(int nPage)
{
	// Abort() unregisters the render, so work on a copy
	const std::vector<CPageRender*> renders = m_renders;
	for (CPageRender* pRender : renders)
	{
		if (nPage < 0 || pRender->GetPage() == nPage)
			pRender->Abort();
	}
}

// CRibbonPDFDoc page access

CRibbonPDFDoc::CachedPage* CRibbonPDFDoc::FindOrLoadPage(int nPage)
{
	ASSERT(nPage >= 0 && nPage < GetPageCount());

	for (auto it = m_pageCache.begin(); it != m_pageCache.end(); ++it)
	{
		if (it->nPage == nPage)
		{
			m_pageCache.splice(m_pageCache.begin(), m_pageCache, it);
			return &m_pageCache.front();
		}
	}

	FPDF_PAGE page = FPDF_LoadPage(m_pdfDoc.get(), nPage);
	if (page == nullptr)
		return nullptr;

	m_pageCache.emplace_front(nPage, m_formHandle.get(), page);

	// Drop the least recently used page, but never one that is being rendered
	if (m_pageCache.size() > kMaxCachedPages)
	{
		for (auto it = std::prev(m_pageCache.end()); it != m_pageCache.begin(); --it)
		{
			if (!IsPageRendering(it->nPage))
			{
				m_pageCache.erase(it);
				break;
			}
		}
	}

	return &m_pageCache.front();
}

FPDF_PAGE CRibbonPDFDoc::GetPage(int nPage)
{
	CachedPage* pEntry = FindOrLoadPage(nPage);
	return pEntry ? pEntry->page.get() : nullptr;
}

FPDF_TEXTPAGE CRibbonPDFDoc::GetTextPage(int nPage)
{
	CachedPage* pEntry = FindOrLoadPage(nPage);
	if (pEntry == nullptr)
		return nullptr;
	if (!pEntry->textPage)
		pEntry->textPage.reset(FPDFText_LoadPage(pEntry->page.get()));
	return pEntry->textPage.get();
}

FPDF_PAGELINK CRibbonPDFDoc::GetWebLinks(int nPage)
{
	FPDF_TEXTPAGE textPage = GetTextPage(nPage);
	if (textPage == nullptr)
		return nullptr;

	CachedPage& entry = m_pageCache.front();  // GetTextPage() moved it to the front
	if (!entry.webLinks)
		entry.webLinks.reset(FPDFLink_LoadWebLinks(textPage));
	return entry.webLinks.get();
}

// CRibbonPDFDoc annotations

ScopedFPDFAnnotation CRibbonPDFDoc::OpenAnnot(int nPage, int nIndex)
{
	FPDF_PAGE page = GetPage(nPage);
	return ScopedFPDFAnnotation(page ? FPDFPage_GetAnnot(page, nIndex) : nullptr);
}

void CRibbonPDFDoc::SetAnnotAuthorAndDate(FPDF_ANNOTATION annot)
{
	WCHAR szUser[256];
	DWORD cchUser = _countof(szUser);
	if (::GetUserNameW(szUser, &cchUser))
		FPDFAnnot_SetStringValue(annot, "T", reinterpret_cast<FPDF_WIDESTRING>(szUser));

	SYSTEMTIME st;
	::GetSystemTime(&st);
	CString strDate;
	strDate.Format(_T("D:%04u%02u%02u%02u%02u%02uZ"), st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
	FPDFAnnot_SetStringValue(annot, "M", ToWide(strDate));
	FPDFAnnot_SetStringValue(annot, "CreationDate", ToWide(strDate));
}

void CRibbonPDFDoc::OnPageChanged(int nPage)
{
	// The text of the page and the added text on it have to be read again
	m_textBlocks.erase(nPage);
	for (CachedPage& entry : m_pageCache)
	{
		if (entry.nPage == nPage)
		{
			entry.webLinks.reset();
			entry.textPage.reset();
		}
	}

	SetModifiedFlag(TRUE);
	UpdateAllViews(nullptr, kHintPageChanged + nPage);
}

// Functions that change annotations stop renders of the page first: a render in progress
// holds the page's annotation list

BOOL CRibbonPDFDoc::AddTextMarkup(int nPage, FPDF_ANNOTATION_SUBTYPE subtype, const std::vector<FS_RECTF>& rects)
{
	CancelRenders(nPage);
	FPDF_PAGE page = GetPage(nPage);
	if (page == nullptr || rects.empty())
		return FALSE;

	ScopedFPDFAnnotation annot(FPDFPage_CreateAnnot(page, subtype));
	if (!annot)
		return FALSE;

	COLORREF color;
	switch (subtype)
	{
	case FPDF_ANNOT_HIGHLIGHT:
		color = RGB(255, 228, 0);
		break;
	case FPDF_ANNOT_UNDERLINE:
		color = RGB(0, 102, 204);
		break;
	default:
		color = RGB(220, 0, 0);
		break;
	}
	FPDFAnnot_SetColor(annot.get(), FPDFANNOT_COLORTYPE_Color, GetRValue(color), GetGValue(color), GetBValue(color), 255);

	// One quadrilateral per text line; FPDFText_GetRect() returns top > bottom
	FS_RECTF bounds = rects.front();
	for (const FS_RECTF& rc : rects)
	{
		const FS_QUADPOINTSF quad = { rc.left, rc.top, rc.right, rc.top, rc.left, rc.bottom, rc.right, rc.bottom };
		FPDFAnnot_AppendAttachmentPoints(annot.get(), &quad);
		bounds.left = (std::min)(bounds.left, rc.left);
		bounds.right = (std::max)(bounds.right, rc.right);
		bounds.top = (std::max)(bounds.top, rc.top);
		bounds.bottom = (std::min)(bounds.bottom, rc.bottom);
	}
	FPDFAnnot_SetRect(annot.get(), &bounds);
	FPDFAnnot_SetFlags(annot.get(), FPDF_ANNOT_FLAG_PRINT);
	SetAnnotAuthorAndDate(annot.get());

	OnPageChanged(nPage);
	return TRUE;
}

BOOL CRibbonPDFDoc::AddNote(int nPage, const FS_POINTF& pt, const CString& strText)
{
	CancelRenders(nPage);
	FPDF_PAGE page = GetPage(nPage);
	if (page == nullptr)
		return FALSE;

	ScopedFPDFAnnotation annot(FPDFPage_CreateAnnot(page, FPDF_ANNOT_TEXT));
	if (!annot)
		return FALSE;

	// The icon's top left corner is at the clicked point
	const FS_RECTF rc = { pt.x, pt.y, pt.x + kNoteSize, pt.y - kNoteSize };
	FPDFAnnot_SetRect(annot.get(), &rc);
	FPDFAnnot_SetColor(annot.get(), FPDFANNOT_COLORTYPE_Color, 255, 210, 0, 255);
	FPDFAnnot_SetStringValue(annot.get(), "Contents", ToWide(strText));
	FPDFAnnot_SetFlags(annot.get(), FPDF_ANNOT_FLAG_PRINT);
	SetAnnotAuthorAndDate(annot.get());

	OnPageChanged(nPage);
	return TRUE;
}

int CRibbonPDFDoc::HitTestAnnot(int nPage, const FS_POINTF& pt)
{
	FPDF_PAGE page = GetPage(nPage);
	if (page == nullptr)
		return -1;

	// Last annotations are drawn on top, so test them first
	for (int i = FPDFPage_GetAnnotCount(page) - 1; i >= 0; i--)
	{
		ScopedFPDFAnnotation annot(FPDFPage_GetAnnot(page, i));
		if (!annot)
			continue;

		// Links and form fields are not comments; popups belong to other annotations
		const FPDF_ANNOTATION_SUBTYPE subtype = FPDFAnnot_GetSubtype(annot.get());
		if (subtype == FPDF_ANNOT_LINK || subtype == FPDF_ANNOT_WIDGET || subtype == FPDF_ANNOT_POPUP)
			continue;
		if (FPDFAnnot_GetFlags(annot.get()) & FPDF_ANNOT_FLAG_HIDDEN)
			continue;

		FS_RECTF rc;
		if (!FPDFAnnot_GetRect(annot.get(), &rc))
			continue;
		if (pt.x >= (std::min)(rc.left, rc.right) && pt.x <= (std::max)(rc.left, rc.right)
			&& pt.y >= (std::min)(rc.top, rc.bottom) && pt.y <= (std::max)(rc.top, rc.bottom))
			return i;
	}
	return -1;
}

BOOL CRibbonPDFDoc::GetAnnotRect(int nPage, int nIndex, FS_RECTF& rect)
{
	ScopedFPDFAnnotation annot = OpenAnnot(nPage, nIndex);
	return annot && FPDFAnnot_GetRect(annot.get(), &rect);
}

CString CRibbonPDFDoc::GetAnnotString(int nPage, int nIndex, LPCSTR lpszKey)
{
	CString strValue;
	ScopedFPDFAnnotation annot = OpenAnnot(nPage, nIndex);
	if (!annot)
		return strValue;

	// The length is in bytes and includes the terminating zero
	const unsigned long cbValue = FPDFAnnot_GetStringValue(annot.get(), lpszKey, nullptr, 0);
	if (cbValue > sizeof(FPDF_WCHAR))
	{
		const int cchValue = static_cast<int>(cbValue / sizeof(FPDF_WCHAR));
		FPDFAnnot_GetStringValue(annot.get(), lpszKey,
			reinterpret_cast<FPDF_WCHAR*>(strValue.GetBuffer(cchValue)), cbValue);
		strValue.ReleaseBuffer(cchValue - 1);
	}
	return strValue;
}

BOOL CRibbonPDFDoc::SetAnnotContents(int nPage, int nIndex, const CString& strText)
{
	CancelRenders(nPage);
	ScopedFPDFAnnotation annot = OpenAnnot(nPage, nIndex);
	if (!annot || !FPDFAnnot_SetStringValue(annot.get(), "Contents", ToWide(strText)))
		return FALSE;

	SetAnnotAuthorAndDate(annot.get());
	OnPageChanged(nPage);
	return TRUE;
}

BOOL CRibbonPDFDoc::DeleteAnnot(int nPage, int nIndex)
{
	CancelRenders(nPage);
	FPDF_PAGE page = GetPage(nPage);
	if (page == nullptr || !FPDFPage_RemoveAnnot(page, nIndex))
		return FALSE;

	OnPageChanged(nPage);
	return TRUE;
}

// CRibbonPDFDoc added text

int CRibbonPDFDoc::GetTextFontCount()
{
	return _countof(kTextFonts);
}

LPCTSTR CRibbonPDFDoc::GetTextFontName(int nFont)
{
	return kTextFonts[(nFont >= 0 && nFont < GetTextFontCount()) ? nFont : 0].pszName;
}

FPDF_FONT CRibbonPDFDoc::GetTextFont(int nFont)
{
	auto it = m_textFonts.find(nFont);
	if (it != m_textFonts.end())
		return it->second;

	TCHAR szPath[MAX_PATH];
	if (nFont < 0 || nFont >= GetTextFontCount()
		|| FAILED(::SHGetFolderPath(nullptr, CSIDL_FONTS, nullptr, SHGFP_TYPE_CURRENT, szPath))
		|| !::PathAppend(szPath, kTextFonts[nFont].pszFile))
		return nullptr;

	std::vector<BYTE> data;
	try
	{
		CFile file(szPath, CFile::modeRead | CFile::shareDenyWrite | CFile::typeBinary);
		const ULONGLONG nLength = file.GetLength();
		if (nLength == 0 || nLength > 64 * 1024 * 1024)
			return nullptr;
		data.resize(static_cast<size_t>(nLength));
		if (file.Read(data.data(), static_cast<UINT>(nLength)) != nLength)
			return nullptr;
	}
	catch (CException* e)
	{
		e->Delete();
		return nullptr;
	}
	catch (const std::bad_alloc&)
	{
		return nullptr;
	}

	// A CID font, so that any Unicode text (Cyrillic too) can be written. PDFium embeds
	// the whole font file into the document, once per font.
	FPDF_FONT font = FPDFText_LoadFont(m_pdfDoc.get(), data.data(), static_cast<uint32_t>(data.size()),
		FPDF_FONT_TRUETYPE, TRUE);
	if (font != nullptr)
		m_textFonts[nFont] = font;
	return font;
}

const std::vector<CRibbonPDFDoc::TextBlock>& CRibbonPDFDoc::GetTextBlocks(int nPage)
{
	auto it = m_textBlocks.find(nPage);
	if (it != m_textBlocks.end())
		return it->second;

	// Pages are searched once, until they change
	std::vector<TextBlock>& blocks = m_textBlocks[nPage];
	FPDF_PAGE page = GetPage(nPage);
	const int nObjects = page ? FPDFPage_CountObjects(page) : 0;
	for (int i = 0; i < nObjects; i++)
	{
		FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, i);
		int nId = -1;
		float left, bottom, right, top;
		if (FPDFPageObj_GetType(object) != FPDF_PAGEOBJ_TEXT || !GetTextMarkParam(object, kTextMarkId, nId)
			|| !FPDFPageObj_GetBounds(object, &left, &bottom, &right, &top))
			continue;

		auto block = std::find_if(blocks.begin(), blocks.end(), [nId](const TextBlock& b) { return b.nId == nId; });
		if (block == blocks.end())
		{
			const TextBlock newBlock = { nId, { left, top, right, bottom } };
			blocks.push_back(newBlock);
		}
		else
		{
			block->rect.left = (std::min)(block->rect.left, left);
			block->rect.right = (std::max)(block->rect.right, right);
			block->rect.top = (std::max)(block->rect.top, top);
			block->rect.bottom = (std::min)(block->rect.bottom, bottom);
		}
	}
	return blocks;
}

void CRibbonPDFDoc::GetTextBlockObjects(FPDF_PAGE page, int nId, std::vector<FPDF_PAGEOBJECT>& objects)
{
	const int nObjects = FPDFPage_CountObjects(page);
	for (int i = 0; i < nObjects; i++)
	{
		FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, i);
		int nObjectId = -1;
		if (FPDFPageObj_GetType(object) == FPDF_PAGEOBJ_TEXT && GetTextMarkParam(object, kTextMarkId, nObjectId)
			&& nObjectId == nId)
			objects.push_back(object);
	}
}

// Writes the lines as text objects, one per line. dAngle is the direction of the text in
// page space (counterclockwise, in radians); the lines go down from ptTopLeft across it.
BOOL CRibbonPDFDoc::InsertTextLines(FPDF_PAGE page, int nId, const FS_POINTF& ptTopLeft, double dAngle,
	const CString& strText, const TextStyle& style)
{
	FPDF_FONT font = GetTextFont(style.nFont);
	if (font == nullptr)
		return FALSE;

	float fAscent = style.fSize * 0.9f;
	FPDFFont_GetAscent(font, style.fSize, &fAscent);
	const double dCos = std::cos(dAngle);
	const double dSin = std::sin(dAngle);

	CString strLines = strText;
	strLines.Replace(_T("\r\n"), _T("\n"));
	strLines.Replace(_T('\r'), _T('\n'));
	int nStart = 0;
	for (int nLine = 0; ; nLine++)
	{
		const int nEnd = strLines.Find(_T('\n'), nStart);
		const CString strLine = (nEnd < 0) ? strLines.Mid(nStart) : strLines.Mid(nStart, nEnd - nStart);
		if (!strLine.IsEmpty())
		{
			// The baseline of the line, measured down from the top left corner
			const double dDown = fAscent + nLine * style.fSize * kLineSpacing;
			FPDF_PAGEOBJECT object = FPDFPageObj_CreateTextObj(m_pdfDoc.get(), font, style.fSize);
			if (object == nullptr)
				return FALSE;
			if (!FPDFText_SetText(object, ToWide(strLine)))
			{
				FPDFPageObj_Destroy(object);
				return FALSE;
			}
			FPDFPageObj_SetFillColor(object, GetRValue(style.color), GetGValue(style.color), GetBValue(style.color), 255);
			FPDFPageObj_Transform(object, dCos, dSin, -dSin, dCos, ptTopLeft.x + dDown * dSin, ptTopLeft.y - dDown * dCos);

			FPDF_PAGEOBJECTMARK mark = FPDFPageObj_AddMark(object, kTextMark);
			if (mark != nullptr)
			{
				FPDFPageObjMark_SetIntParam(m_pdfDoc.get(), object, mark, kTextMarkId, nId);
				FPDFPageObjMark_SetIntParam(m_pdfDoc.get(), object, mark, kTextMarkLine, nLine);
				FPDFPageObjMark_SetIntParam(m_pdfDoc.get(), object, mark, kTextMarkFont, style.nFont);
			}
			FPDFPage_InsertObject(page, object);     // the page owns it now
		}
		if (nEnd < 0)
			break;
		nStart = nEnd + 1;
	}
	return TRUE;
}

// Writes the changed objects into the page content and tells the views
BOOL CRibbonPDFDoc::FinishPageEdit(int nPage, FPDF_PAGE page)
{
	const BOOL bGenerated = FPDFPage_GenerateContent(page);
	OnPageChanged(nPage);
	return bGenerated;
}

int CRibbonPDFDoc::AddTextBlock(int nPage, const FS_POINTF& ptTopLeft, const CString& strText, const TextStyle& style)
{
	CString strCheck = strText;
	strCheck.Trim();
	if (!CanEditContent() || strCheck.IsEmpty())
		return -1;

	CancelRenders(nPage);
	FPDF_PAGE page = GetPage(nPage);
	if (page == nullptr)
		return -1;

	int nId = 1;
	for (const TextBlock& block : GetTextBlocks(nPage))
		nId = (std::max)(nId, block.nId + 1);

	// Upright as the page is shown: along the page's own rotation
	const double dAngle = FPDFPage_GetRotation(page) * 3.14159265358979 / 2;
	if (!InsertTextLines(page, nId, ptTopLeft, dAngle, strText, style))
	{
		FinishPageEdit(nPage, page);    // whatever lines were added
		return -1;
	}
	return FinishPageEdit(nPage, page) ? nId : -1;
}

int CRibbonPDFDoc::HitTestTextBlock(int nPage, const FS_POINTF& pt)
{
	const std::vector<TextBlock>& blocks = GetTextBlocks(nPage);
	const float kTolerance = 2.0f;
	for (auto it = blocks.rbegin(); it != blocks.rend(); ++it)
	{
		if (pt.x >= it->rect.left - kTolerance && pt.x <= it->rect.right + kTolerance
			&& pt.y >= it->rect.bottom - kTolerance && pt.y <= it->rect.top + kTolerance)
			return it->nId;
	}
	return -1;
}

BOOL CRibbonPDFDoc::GetTextBlockRect(int nPage, int nId, FS_RECTF& rect)
{
	for (const TextBlock& block : GetTextBlocks(nPage))
	{
		if (block.nId == nId)
		{
			rect = block.rect;
			return TRUE;
		}
	}
	return FALSE;
}

BOOL CRibbonPDFDoc::GetTextBlock(int nPage, int nId, CString& strText, TextStyle& style)
{
	FPDF_TEXTPAGE textPage = GetTextPage(nPage);
	FPDF_PAGE page = GetPage(nPage);
	std::vector<FPDF_PAGEOBJECT> objects;
	if (textPage == nullptr || page == nullptr)
		return FALSE;
	GetTextBlockObjects(page, nId, objects);
	if (objects.empty())
		return FALSE;

	// The style of the first object
	style.nFont = 0;
	GetTextMarkParam(objects.front(), kTextMarkFont, style.nFont);
	if (style.nFont < 0 || style.nFont >= GetTextFontCount())
		style.nFont = 0;
	style.fSize = 12;
	FPDFTextObj_GetFontSize(objects.front(), &style.fSize);
	unsigned int r = 0, g = 0, b = 0, a = 0;
	FPDFPageObj_GetFillColor(objects.front(), &r, &g, &b, &a);
	style.color = RGB(r, g, b);

	// The lines, in order; empty lines have no objects
	std::map<int, CString> lines;
	int nLastLine = 0;
	for (FPDF_PAGEOBJECT object : objects)
	{
		int nLine = 0;
		GetTextMarkParam(object, kTextMarkLine, nLine);
		nLine = (std::max)(nLine, 0);
		nLastLine = (std::max)(nLastLine, nLine);

		// The length is in bytes and includes the terminating zero
		const unsigned long cbText = FPDFTextObj_GetText(object, textPage, nullptr, 0);
		if (cbText > sizeof(WCHAR))
		{
			const int cchText = static_cast<int>(cbText / sizeof(WCHAR));
			CString strLine;
			FPDFTextObj_GetText(object, textPage, reinterpret_cast<FPDF_WCHAR*>(strLine.GetBuffer(cchText)), cbText);
			strLine.ReleaseBuffer(cchText - 1);
			lines[nLine] += strLine;
		}
	}

	strText.Empty();
	for (int nLine = 0; nLine <= nLastLine; nLine++)
	{
		if (nLine > 0)
			strText += _T("\r\n");
		auto it = lines.find(nLine);
		if (it != lines.end())
			strText += it->second;
	}
	return TRUE;
}

BOOL CRibbonPDFDoc::ChangeTextBlock(int nPage, int nId, const CString& strText, const TextStyle& style)
{
	if (!CanEditContent())
		return FALSE;

	CancelRenders(nPage);
	FPDF_PAGE page = GetPage(nPage);
	std::vector<FPDF_PAGEOBJECT> oldObjects;
	if (page != nullptr)
		GetTextBlockObjects(page, nId, oldObjects);
	if (oldObjects.empty())
		return FALSE;

	// Keep the top left corner and the direction: work them out from one of the lines
	FPDF_PAGEOBJECT object = oldObjects.front();
	int nLine = 0;
	GetTextMarkParam(object, kTextMarkLine, nLine);
	float fSize = style.fSize, fAscent = 0;
	FPDFTextObj_GetFontSize(object, &fSize);
	if (!FPDFFont_GetAscent(FPDFTextObj_GetFont(object), fSize, &fAscent))
		fAscent = fSize * 0.9f;
	FS_MATRIX matrix = {};
	if (!FPDFPageObj_GetMatrix(object, &matrix))
		return FALSE;
	const double dAngle = std::atan2(matrix.b, matrix.a);
	const double dDown = fAscent + (std::max)(nLine, 0) * fSize * kLineSpacing;
	FS_POINTF ptTopLeft;
	ptTopLeft.x = static_cast<float>(matrix.e - dDown * std::sin(dAngle));
	ptTopLeft.y = static_cast<float>(matrix.f + dDown * std::cos(dAngle));

	// The new lines first, then the old ones go
	if (!InsertTextLines(page, nId, ptTopLeft, dAngle, strText, style))
	{
		FinishPageEdit(nPage, page);
		return FALSE;
	}
	for (FPDF_PAGEOBJECT oldObject : oldObjects)
	{
		if (FPDFPage_RemoveObject(page, oldObject))
			FPDFPageObj_Destroy(oldObject);
	}
	return FinishPageEdit(nPage, page);
}

BOOL CRibbonPDFDoc::MoveTextBlock(int nPage, int nId, float dx, float dy)
{
	if (!CanEditContent())
		return FALSE;

	CancelRenders(nPage);
	FPDF_PAGE page = GetPage(nPage);
	std::vector<FPDF_PAGEOBJECT> objects;
	if (page != nullptr)
		GetTextBlockObjects(page, nId, objects);
	if (objects.empty())
		return FALSE;

	for (FPDF_PAGEOBJECT object : objects)
		FPDFPageObj_Transform(object, 1, 0, 0, 1, dx, dy);
	return FinishPageEdit(nPage, page);
}

BOOL CRibbonPDFDoc::DeleteTextBlock(int nPage, int nId)
{
	if (!CanEditContent())
		return FALSE;

	CancelRenders(nPage);
	FPDF_PAGE page = GetPage(nPage);
	std::vector<FPDF_PAGEOBJECT> objects;
	if (page != nullptr)
		GetTextBlockObjects(page, nId, objects);
	if (objects.empty())
		return FALSE;

	for (FPDF_PAGEOBJECT object : objects)
	{
		if (FPDFPage_RemoveObject(page, object))
			FPDFPageObj_Destroy(object);
	}
	return FinishPageEdit(nPage, page);
}

int CRibbonPDFDoc::GetBlock(void* param, unsigned long position, unsigned char* pBuf, unsigned long size)
{
	CFile* pFile = static_cast<CFile*>(param);
	try
	{
		pFile->Seek(position, CFile::begin);
		return pFile->Read(pBuf, size) == size ? 1 : 0;
	}
	catch (CException* e)
	{
		e->Delete();
		return 0;
	}
}

// CRibbonPDFDoc commands

void CRibbonPDFDoc::OnUpdateFileSaveAs(CCmdUI* pCmdUI)
{
	pCmdUI->Enable(IsLoaded());
}

// CRibbonPDFDoc diagnostics

#ifdef _DEBUG
void CRibbonPDFDoc::AssertValid() const
{
	CDocument::AssertValid();
}

void CRibbonPDFDoc::Dump(CDumpContext& dc) const
{
	CDocument::Dump(dc);
}
#endif //_DEBUG
