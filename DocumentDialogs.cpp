// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// DocumentDialogs.cpp : dialogs showing document information: properties, attachments, notes,
// added text
//

#include "pch.h"
#include "framework.h"
#include "afxdialogex.h"
#include "RibbonPDF.h"
#include "RibbonPDFDoc.h"
#include "DocumentDialogs.h"

#include <fpdf_attachment.h>
#include <fpdf_catalog.h>
#include <fpdf_doc.h>

#include <algorithm>
#include <vector>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

namespace
{
	// Reads a UTF-16 string returned by a PDFium function that takes a buffer size in bytes
	template <typename Getter>
	CString GetPdfString(Getter getter)
	{
		CString str;
		const unsigned long cb = getter(nullptr, 0);
		if (cb > sizeof(WCHAR))
		{
			const int cch = static_cast<int>(cb / sizeof(WCHAR));
			getter(str.GetBuffer(cch), cb);
			str.ReleaseBuffer(cch - 1);
		}
		return str;
	}

	// "D:YYYYMMDDHHmmSSOHH'mm'" -> "YYYY-MM-DD HH:mm:SS +HH:mm"
	CString FormatPdfDate(CString str)
	{
		if (str.Left(2) == _T("D:"))
			str = str.Mid(2);
		if (str.GetLength() < 8)
			return str;

		CString strResult = str.Left(4) + _T("-") + str.Mid(4, 2) + _T("-") + str.Mid(6, 2);
		if (str.GetLength() >= 12)
			strResult += _T(" ") + str.Mid(8, 2) + _T(":") + str.Mid(10, 2);
		if (str.GetLength() >= 14)
			strResult += _T(":") + str.Mid(12, 2);

		const CString strZone = str.Mid(14);
		if (strZone.Left(1) == _T("Z"))
			strResult += _T(" UTC");
		else if (strZone.GetLength() >= 3 && (strZone[0] == _T('+') || strZone[0] == _T('-')))
			strResult += _T(" ") + strZone.Left(3) + _T(":") + (strZone.GetLength() >= 6 ? strZone.Mid(4, 2) : CString(_T("00")));
		return strResult;
	}

	CString LoadStr(UINT nID)
	{
		CString str;
		VERIFY(str.LoadString(nID));
		return str;
	}

	CString FormatFileSize(ULONGLONG nBytes)
	{
		CString strShort;
		if (nBytes >= 1024 * 1024)
			strShort.Format(LoadStr(IDS_SIZE_MB), nBytes / (1024.0 * 1024.0));
		else if (nBytes >= 1024)
			strShort.Format(LoadStr(IDS_SIZE_KB), nBytes / 1024.0);
		else
			strShort.Format(LoadStr(IDS_SIZE_BYTES), nBytes);

		CString strBytes;
		strBytes.Format(_T("%I64u"), nBytes);
		CString strFormat, strResult;
		VERIFY(strFormat.LoadString(IDS_VALUE_FILESIZE));
		strResult.Format(strFormat, static_cast<LPCTSTR>(strShort), static_cast<LPCTSTR>(strBytes));
		return strResult;
	}
}


// CPropertiesDlg

CPropertiesDlg::CPropertiesDlg(CRibbonPDFDoc* pDoc, CWnd* pParent /*=nullptr*/)
	: CDialogEx(IDD_PROPERTIES, pParent)
	, m_pDoc(pDoc)
{
}

BEGIN_MESSAGE_MAP(CPropertiesDlg, CDialogEx)
END_MESSAGE_MAP()

void CPropertiesDlg::AddProperty(UINT nIDName, const CString& strValue)
{
	const int nItem = m_wndList.InsertItem(m_wndList.GetItemCount(), LoadStr(nIDName));
	m_wndList.SetItemText(nItem, 1, strValue);
}

BOOL CPropertiesDlg::OnInitDialog()
{
	CDialogEx::OnInitDialog();

	m_wndList.SubclassDlgItem(IDC_PROPERTY_LIST, this);
	m_wndList.SetExtendedStyle(LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP | LVS_EX_DOUBLEBUFFER);
	// Leave room for the vertical scroll bar the list will need
	CRect rcList;
	m_wndList.GetClientRect(&rcList);
	const int cxList = rcList.Width() - ::GetSystemMetrics(SM_CXVSCROLL);
	const int cxName = cxList * 35 / 100;
	m_wndList.InsertColumn(0, LoadStr(IDS_COLUMN_PROPERTY), LVCFMT_LEFT, cxName);
	m_wndList.InsertColumn(1, LoadStr(IDS_COLUMN_VALUE), LVCFMT_LEFT, cxList - cxName);

	FPDF_DOCUMENT doc = m_pDoc->GetHandle();

	// File
	const CString strPath = m_pDoc->GetPathName();
	const int nSlash = strPath.ReverseFind(_T('\\'));
	AddProperty(IDS_PROP_FILE, strPath.Mid(nSlash + 1));
	AddProperty(IDS_PROP_FOLDER, nSlash > 0 ? strPath.Left(nSlash) : CString());
	CFileStatus status;
	if (CFile::GetStatus(strPath, status))
		AddProperty(IDS_PROP_FILESIZE, FormatFileSize(status.m_size));

	// Document information dictionary
	auto meta = [doc](LPCSTR lpszTag)
	{
		return GetPdfString([doc, lpszTag](WCHAR* pBuffer, unsigned long cb)
			{ return FPDF_GetMetaText(doc, lpszTag, pBuffer, cb); });
	};
	AddProperty(IDS_PROP_TITLE, meta("Title"));
	AddProperty(IDS_PROP_AUTHOR, meta("Author"));
	AddProperty(IDS_PROP_SUBJECT, meta("Subject"));
	AddProperty(IDS_PROP_KEYWORDS, meta("Keywords"));
	AddProperty(IDS_PROP_CREATOR, meta("Creator"));
	AddProperty(IDS_PROP_PRODUCER, meta("Producer"));
	AddProperty(IDS_PROP_CREATED, FormatPdfDate(meta("CreationDate")));
	AddProperty(IDS_PROP_MODIFIED, FormatPdfDate(meta("ModDate")));

	// Structure
	CString strValue;
	int nVersion = 0;
	if (FPDF_GetFileVersion(doc, &nVersion))
	{
		strValue.Format(_T("%d.%d"), nVersion / 10, nVersion % 10);
		AddProperty(IDS_PROP_VERSION, strValue);
	}
	strValue.Format(_T("%d"), m_pDoc->GetPageCount());
	AddProperty(IDS_PROP_PAGES, strValue);
	if (m_pDoc->GetPageCount() > 0)
	{
		const FS_SIZEF& size = m_pDoc->GetPageSize(0);
		CString strFormat = LoadStr(IDS_VALUE_PAGESIZE);
		strValue.Format(strFormat, size.width * 25.4 / 72, size.height * 25.4 / 72, size.width / 72.0, size.height / 72.0);
		AddProperty(IDS_PROP_PAGESIZE, strValue);
	}
	AddProperty(IDS_PROP_TAGGED, LoadStr(FPDFCatalog_IsTagged(doc) ? IDS_VALUE_YES : IDS_VALUE_NO));

	UINT nIDForms = IDS_VALUE_NONE;
	switch (FPDF_GetFormType(doc))
	{
	case FORMTYPE_ACRO_FORM:
		nIDForms = IDS_VALUE_FORM_ACRO;
		break;
	case FORMTYPE_XFA_FULL:
	case FORMTYPE_XFA_FOREGROUND:
		nIDForms = IDS_VALUE_FORM_XFA;
		break;
	}
	AddProperty(IDS_PROP_FORMS, LoadStr(nIDForms));

	// Security
	const int nRevision = FPDF_GetSecurityHandlerRevision(doc);
	if (nRevision < 0)
		strValue = LoadStr(IDS_VALUE_NONE);
	else
		strValue.Format(LoadStr(IDS_VALUE_ENCRYPTED), nRevision);
	AddProperty(IDS_PROP_SECURITY, strValue);
	AddProperty(IDS_PROP_PRINTING, LoadStr(m_pDoc->CanPrint() ? IDS_VALUE_ALLOWED : IDS_VALUE_NOT_ALLOWED));
	AddProperty(IDS_PROP_COPYING, LoadStr(m_pDoc->CanCopy() ? IDS_VALUE_ALLOWED : IDS_VALUE_NOT_ALLOWED));
	AddProperty(IDS_PROP_ANNOTATING, LoadStr(m_pDoc->CanAnnotate() ? IDS_VALUE_ALLOWED : IDS_VALUE_NOT_ALLOWED));

	return TRUE;
}


// CAttachmentsDlg

CAttachmentsDlg::CAttachmentsDlg(CRibbonPDFDoc* pDoc, CWnd* pParent /*=nullptr*/)
	: CDialogEx(IDD_ATTACHMENTS, pParent)
	, m_pDoc(pDoc)
{
}

BEGIN_MESSAGE_MAP(CAttachmentsDlg, CDialogEx)
	ON_BN_CLICKED(IDC_SAVE_ATTACHMENT, &CAttachmentsDlg::OnSaveAttachment)
	ON_NOTIFY(LVN_ITEMCHANGED, IDC_ATTACHMENT_LIST, &CAttachmentsDlg::OnItemChanged)
	ON_NOTIFY(LVN_ITEMACTIVATE, IDC_ATTACHMENT_LIST, &CAttachmentsDlg::OnItemActivate)
END_MESSAGE_MAP()

BOOL CAttachmentsDlg::OnInitDialog()
{
	CDialogEx::OnInitDialog();

	m_wndList.SubclassDlgItem(IDC_ATTACHMENT_LIST, this);
	m_wndList.SetExtendedStyle(LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP | LVS_EX_DOUBLEBUFFER);
	CRect rcList;
	m_wndList.GetClientRect(&rcList);
	const int cxSize = rcList.Width() * 30 / 100;
	m_wndList.InsertColumn(0, LoadStr(IDS_COLUMN_NAME), LVCFMT_LEFT, rcList.Width() - cxSize);
	m_wndList.InsertColumn(1, LoadStr(IDS_COLUMN_SIZE), LVCFMT_RIGHT, cxSize);

	FPDF_DOCUMENT doc = m_pDoc->GetHandle();
	const int nCount = FPDFDoc_GetAttachmentCount(doc);
	for (int i = 0; i < nCount; i++)
	{
		FPDF_ATTACHMENT attachment = FPDFDoc_GetAttachment(doc, i);
		if (attachment == nullptr)
			continue;

		const CString strName = GetPdfString([attachment](WCHAR* pBuffer, unsigned long cb)
			{ return FPDFAttachment_GetName(attachment, reinterpret_cast<FPDF_WCHAR*>(pBuffer), cb); });
		unsigned long cbFile = 0;
		CString strSize;
		if (FPDFAttachment_GetFile(attachment, nullptr, 0, &cbFile))
			strSize.Format(_T("%lu"), cbFile);

		const int nItem = m_wndList.InsertItem(m_wndList.GetItemCount(), strName);
		m_wndList.SetItemText(nItem, 1, strSize);
		m_wndList.SetItemData(nItem, static_cast<DWORD_PTR>(i));
	}

	if (m_wndList.GetItemCount() > 0)
		m_wndList.SetItemState(0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
	UpdateButtons();
	return TRUE;
}

void CAttachmentsDlg::UpdateButtons()
{
	GetDlgItem(IDC_SAVE_ATTACHMENT)->EnableWindow(m_wndList.GetSelectedCount() > 0);
}

void CAttachmentsDlg::OnItemChanged(NMHDR* /*pNMHDR*/, LRESULT* pResult)
{
	UpdateButtons();
	*pResult = 0;
}

void CAttachmentsDlg::OnItemActivate(NMHDR* /*pNMHDR*/, LRESULT* pResult)
{
	OnSaveAttachment();
	*pResult = 0;
}

void CAttachmentsDlg::OnSaveAttachment()
{
	const int nItem = m_wndList.GetNextItem(-1, LVNI_SELECTED);
	if (nItem < 0)
		return;

	FPDF_ATTACHMENT attachment = FPDFDoc_GetAttachment(m_pDoc->GetHandle(), static_cast<int>(m_wndList.GetItemData(nItem)));
	unsigned long cbFile = 0;
	if (attachment == nullptr || !FPDFAttachment_GetFile(attachment, nullptr, 0, &cbFile))
		return;

	// The name comes from the document: keep only the file name part
	CString strName = m_wndList.GetItemText(nItem, 0);
	const int nSeparator = strName.FindOneOf(_T("\\/:")) >= 0 ? (std::max)(strName.ReverseFind(_T('\\')),
		(std::max)(strName.ReverseFind(_T('/')), strName.ReverseFind(_T(':')))) : -1;
	strName = strName.Mid(nSeparator + 1);

	CFileDialog dlg(FALSE, nullptr, strName, OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST,
		LoadStr(IDS_FILTER_ALL_FILES), this);
	if (dlg.DoModal() != IDOK)
		return;

	// A large attachment may not fit into memory on a small computer
	std::vector<BYTE> data;
	try
	{
		data.resize(cbFile);
	}
	catch (const std::bad_alloc&)
	{
		AfxMessageBox(AFX_IDP_FAILED_MEMORY_ALLOC, MB_ICONEXCLAMATION);
		return;
	}
	unsigned long cbRead = 0;
	BOOL bSaved = cbFile == 0 || (FPDFAttachment_GetFile(attachment, data.data(), cbFile, &cbRead) && cbRead == cbFile);
	if (bSaved)
	{
		try
		{
			CFile file(dlg.GetPathName(), CFile::modeCreate | CFile::modeWrite | CFile::typeBinary);
			file.Write(data.data(), cbFile);
			file.Close();
		}
		catch (CException* e)
		{
			e->Delete();
			bSaved = FALSE;
		}
	}

	if (!bSaved)
	{
		CString strMessage;
		AfxFormatString1(strMessage, IDS_ATTACHMENT_SAVE_FAILED, dlg.GetPathName());
		AfxMessageBox(strMessage, MB_ICONEXCLAMATION);
	}
}


// CNoteDlg

CNoteDlg::CNoteDlg(CWnd* pParent /*=nullptr*/)
	: CDialogEx(IDD_NOTE, pParent)
	, m_bReadOnly(FALSE)
	, m_bCanDelete(FALSE)
{
}

BEGIN_MESSAGE_MAP(CNoteDlg, CDialogEx)
	ON_BN_CLICKED(IDC_DELETE_NOTE, &CNoteDlg::OnDelete)
END_MESSAGE_MAP()

BOOL CNoteDlg::OnInitDialog()
{
	CDialogEx::OnInitDialog();

	// PDF text uses CR, CRLF or LF for line breaks; the edit control needs CRLF
	CString strText = m_strText;
	strText.Replace(_T("\r\n"), _T("\n"));
	strText.Replace(_T("\r"), _T("\n"));
	strText.Replace(_T("\n"), _T("\r\n"));

	CEdit* pEdit = static_cast<CEdit*>(GetDlgItem(IDC_NOTE_TEXT));
	pEdit->SetWindowText(strText);
	pEdit->SetReadOnly(m_bReadOnly);
	SetDlgItemText(IDC_NOTE_INFO, m_strAuthor);
	GetDlgItem(IDC_DELETE_NOTE)->ShowWindow(m_bCanDelete ? SW_SHOW : SW_HIDE);

	pEdit->SetFocus();
	pEdit->SetSel(-1, -1);
	return FALSE;   // the focus has been set
}

void CNoteDlg::OnOK()
{
	CEdit* pEdit = static_cast<CEdit*>(GetDlgItem(IDC_NOTE_TEXT));
	if (pEdit->GetModify())
	{
		pEdit->GetWindowText(m_strText);
		m_strText.Replace(_T("\r\n"), _T("\r"));
	}
	CDialogEx::OnOK();
}

void CNoteDlg::OnDelete()
{
	EndDialog(IDDELETE);
}

// CTextDlg

namespace
{
	const int kTextSizes[] = { 8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 36, 48, 72 };
	const float kMinTextSize = 4.0f;
	const float kMaxTextSize = 400.0f;
}

CTextDlg::CTextDlg(CWnd* pParent /*=nullptr*/)
	: CDialogEx(IDD_ADD_TEXT, pParent)
	, m_nFont(0)
	, m_fSize(12.0f)
	, m_color(RGB(0, 0, 0))
	, m_bCanDelete(FALSE)
{
}

BEGIN_MESSAGE_MAP(CTextDlg, CDialogEx)
	ON_BN_CLICKED(IDC_DELETE_TEXT, &CTextDlg::OnDelete)
END_MESSAGE_MAP()

BOOL CTextDlg::OnInitDialog()
{
	CDialogEx::OnInitDialog();

	CComboBox* pFonts = static_cast<CComboBox*>(GetDlgItem(IDC_TEXT_FONT));
	for (int i = 0; i < CRibbonPDFDoc::GetTextFontCount(); i++)
		pFonts->AddString(CRibbonPDFDoc::GetTextFontName(i));
	pFonts->SetCurSel((m_nFont >= 0 && m_nFont < CRibbonPDFDoc::GetTextFontCount()) ? m_nFont : 0);

	CComboBox* pSizes = static_cast<CComboBox*>(GetDlgItem(IDC_TEXT_SIZE));
	CString strSize;
	for (int nSize : kTextSizes)
	{
		strSize.Format(_T("%d"), nSize);
		pSizes->AddString(strSize);
	}
	strSize.Format(_T("%g"), m_fSize);
	pSizes->SetWindowText(strSize);

	m_wndColor.SubclassDlgItem(IDC_TEXT_COLOR, this);
	m_wndColor.SetColor(m_color);
	m_wndColor.EnableOtherButton(LoadStr(IDS_COLOR_OTHER));

	GetDlgItem(IDC_DELETE_TEXT)->ShowWindow(m_bCanDelete ? SW_SHOW : SW_HIDE);

	CEdit* pEdit = static_cast<CEdit*>(GetDlgItem(IDC_TEXT_EDIT));
	pEdit->SetWindowText(m_strText);
	pEdit->SetFocus();
	pEdit->SetSel(-1, -1);
	return FALSE;   // the focus has been set
}

void CTextDlg::OnOK()
{
	GetDlgItemText(IDC_TEXT_EDIT, m_strText);
	CString strCheck = m_strText;
	strCheck.Trim();
	if (strCheck.IsEmpty())
	{
		// No text: nothing to add, or the existing text is removed
		EndDialog(m_bCanDelete ? IDDELETE : IDCANCEL);
		return;
	}

	const int nFont = static_cast<CComboBox*>(GetDlgItem(IDC_TEXT_FONT))->GetCurSel();
	m_nFont = (nFont >= 0) ? nFont : 0;

	// "10,5" is accepted as well as "10.5"
	CString strSize;
	GetDlgItemText(IDC_TEXT_SIZE, strSize);
	strSize.Replace(_T(','), _T('.'));
	const float fSize = static_cast<float>(_tstof(strSize));
	if (fSize > 0)
		m_fSize = (std::min)((std::max)(fSize, kMinTextSize), kMaxTextSize);

	m_color = m_wndColor.GetColor();
	CDialogEx::OnOK();
}

void CTextDlg::OnDelete()
{
	EndDialog(IDDELETE);
}
