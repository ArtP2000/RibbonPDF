// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// DocumentDialogs.h : dialogs showing document information: properties, attachments, notes,
// added text
//

#pragma once

class CRibbonPDFDoc;


// CPropertiesDlg: metadata, version, security and permissions of the document

class CPropertiesDlg : public CDialogEx
{
public:
	explicit CPropertiesDlg(CRibbonPDFDoc* pDoc, CWnd* pParent = nullptr);

#ifdef AFX_DESIGN_TIME
	enum { IDD = IDD_PROPERTIES };
#endif

protected:
	virtual BOOL OnInitDialog();
	void AddProperty(UINT nIDName, const CString& strValue);

	CRibbonPDFDoc* m_pDoc;
	CListCtrl m_wndList;

	DECLARE_MESSAGE_MAP()
};


// CAttachmentsDlg: lists files embedded in the document and saves them to disk

class CAttachmentsDlg : public CDialogEx
{
public:
	explicit CAttachmentsDlg(CRibbonPDFDoc* pDoc, CWnd* pParent = nullptr);

#ifdef AFX_DESIGN_TIME
	enum { IDD = IDD_ATTACHMENTS };
#endif

protected:
	virtual BOOL OnInitDialog();
	void UpdateButtons();

	CRibbonPDFDoc* m_pDoc;
	CListCtrl m_wndList;

	afx_msg void OnSaveAttachment();
	afx_msg void OnItemChanged(NMHDR* pNMHDR, LRESULT* pResult);
	afx_msg void OnItemActivate(NMHDR* pNMHDR, LRESULT* pResult);
	DECLARE_MESSAGE_MAP()
};


// CNoteDlg: shows and edits the text of a comment

class CNoteDlg : public CDialogEx
{
public:
	enum { IDDELETE = IDC_DELETE_NOTE };    // DoModal() result when the comment is to be deleted

	explicit CNoteDlg(CWnd* pParent = nullptr);

#ifdef AFX_DESIGN_TIME
	enum { IDD = IDD_NOTE };
#endif

	CString m_strText;      // as stored in PDF: lines separated by CR
	CString m_strAuthor;
	BOOL m_bReadOnly;
	BOOL m_bCanDelete;

protected:
	virtual BOOL OnInitDialog();
	virtual void OnOK();

	afx_msg void OnDelete();
	DECLARE_MESSAGE_MAP()
};


// CTextDlg: text added to a page, with its font, size and color

class CTextDlg : public CDialogEx
{
public:
	enum { IDDELETE = IDC_DELETE_TEXT };    // DoModal() result when the text is to be deleted

	explicit CTextDlg(CWnd* pParent = nullptr);

#ifdef AFX_DESIGN_TIME
	enum { IDD = IDD_ADD_TEXT };
#endif

	CString m_strText;      // lines separated by CR LF
	int m_nFont;            // CRibbonPDFDoc::GetTextFontName()
	float m_fSize;          // in points
	COLORREF m_color;
	BOOL m_bCanDelete;      // editing text that is already on the page

protected:
	virtual BOOL OnInitDialog();
	virtual void OnOK();

	CMFCColorButton m_wndColor;

	afx_msg void OnDelete();
	DECLARE_MESSAGE_MAP()
};
