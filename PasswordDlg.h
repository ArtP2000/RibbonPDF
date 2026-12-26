// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// PasswordDlg.h : interface of the CPasswordDlg class
//

#pragma once


// CPasswordDlg dialog: asks for the password of an encrypted PDF document

class CPasswordDlg : public CDialogEx
{
public:
	explicit CPasswordDlg(BOOL bRetry, CWnd* pParent = nullptr);

// Dialog Data
#ifdef AFX_DESIGN_TIME
	enum { IDD = IDD_PASSWORD };
#endif

	CString m_strPassword;

protected:
	virtual void DoDataExchange(CDataExchange* pDX);    // DDX/DDV support
	virtual BOOL OnInitDialog();

// Implementation
protected:
	BOOL m_bRetry;  // a previous password was rejected

	DECLARE_MESSAGE_MAP()
};
