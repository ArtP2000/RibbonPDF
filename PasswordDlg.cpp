// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// PasswordDlg.cpp : implementation of the CPasswordDlg class
//

#include "pch.h"
#include "framework.h"
#include "afxdialogex.h"
#include "RibbonPDF.h"
#include "PasswordDlg.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#endif


// CPasswordDlg

CPasswordDlg::CPasswordDlg(BOOL bRetry, CWnd* pParent /*=nullptr*/)
	: CDialogEx(IDD_PASSWORD, pParent)
	, m_bRetry(bRetry)
{
}

void CPasswordDlg::DoDataExchange(CDataExchange* pDX)
{
	CDialogEx::DoDataExchange(pDX);
	DDX_Text(pDX, IDC_PASSWORD, m_strPassword);
}

BEGIN_MESSAGE_MAP(CPasswordDlg, CDialogEx)
END_MESSAGE_MAP()


// CPasswordDlg message handlers

BOOL CPasswordDlg::OnInitDialog()
{
	CDialogEx::OnInitDialog();

	if (m_bRetry)
	{
		CString strPrompt;
		VERIFY(strPrompt.LoadString(IDS_PASSWORD_RETRY));
		SetDlgItemText(IDC_PASSWORD_PROMPT, strPrompt);
	}

	return TRUE;  // focus goes to the password edit box
}
