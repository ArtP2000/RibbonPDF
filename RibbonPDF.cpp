// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// RibbonPDF.cpp : the application class
//

#include "pch.h"
#include "framework.h"
#include "afxwinappex.h"
#include "afxdialogex.h"
#include "RibbonPDF.h"
#include "MainFrm.h"

#include "RibbonPDFDoc.h"
#include "RibbonPDFView.h"

#include <algorithm>
#include <iterator>
#include <vector>

#include <shlwapi.h>

#pragma comment(lib, "version.lib")
#pragma comment(lib, "shlwapi.lib")

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

namespace
{
	const LPCTSTR kRegistryKey = _T("RibbonPDF");     // HKEY_CURRENT_USER\Software\<this>\<app name>
	const LPCTSTR kSettingsSection = _T("Settings");
	const LPCTSTR kLanguageValue = _T("Language");
	const LPCTSTR kRussianResourceDll = _T("RibbonPDFRUS.dll");
}


// CRibbonPDFApp

BEGIN_MESSAGE_MAP(CRibbonPDFApp, CWinAppEx)
	ON_COMMAND(ID_APP_ABOUT, &CRibbonPDFApp::OnAppAbout)
	// Standard file based document commands (a reader: no "New")
	ON_COMMAND(ID_FILE_OPEN, &CWinAppEx::OnFileOpen)
	ON_COMMAND(ID_FILE_PRINT_SETUP, &CWinAppEx::OnFilePrintSetup)
	// Settings
	ON_COMMAND(ID_VIEW_SMOOTH_SCROLLING, &CRibbonPDFApp::OnViewSmoothScrolling)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SMOOTH_SCROLLING, &CRibbonPDFApp::OnUpdateViewSmoothScrolling)
	ON_COMMAND(ID_VIEW_SMOOTH_ZOOM, &CRibbonPDFApp::OnViewSmoothZoom)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SMOOTH_ZOOM, &CRibbonPDFApp::OnUpdateViewSmoothZoom)
	ON_COMMAND(ID_FILE_PRINT_FIT, &CRibbonPDFApp::OnFilePrintFit)
	ON_UPDATE_COMMAND_UI(ID_FILE_PRINT_FIT, &CRibbonPDFApp::OnUpdateFilePrintFit)
	ON_COMMAND(ID_FILE_PRINT_ACTUAL, &CRibbonPDFApp::OnFilePrintActual)
	ON_UPDATE_COMMAND_UI(ID_FILE_PRINT_ACTUAL, &CRibbonPDFApp::OnUpdateFilePrintActual)
END_MESSAGE_MAP()


// CRibbonPDFApp construction

CRibbonPDFApp::CRibbonPDFApp() noexcept
	: m_bSmoothScrolling(TRUE)
	, m_bSmoothZoom(TRUE)
	, m_bNightMode(FALSE)
	, m_bFastRendering(FALSE)
	, m_nPageCacheMB(kDefaultPageCacheMB)
	, m_nPageLayout(kContinuous)
	, m_nLanguage(kLanguageAuto)
	, m_nTextFont(0)
	, m_fTextSize(12.0f)
	, m_clrText(RGB(0, 0, 0))
{
	// Groups the program's windows on the Windows 7+ taskbar
	SetAppID(_T("ArtP2000.RibbonPDF"));
}

// The one and only CRibbonPDFApp object

CRibbonPDFApp theApp;


// CRibbonPDFApp initialization

BOOL CRibbonPDFApp::InitInstance()
{
	// Needed when the manifest asks for version 6 of the common controls
	INITCOMMONCONTROLSEX InitCtrls;
	InitCtrls.dwSize = sizeof(InitCtrls);
	InitCtrls.dwICC = ICC_WIN95_CLASSES;
	InitCommonControlsEx(&InitCtrls);

	CWinAppEx::InitInstance();

	// Initialize PDFium before anything that can fail: ExitInstance() always releases it
	FPDF_LIBRARY_CONFIG config = {};
	config.version = 2;
	FPDF_InitLibraryWithConfig(&config);

	if (!AfxOleInit())
	{
		AfxMessageBox(IDP_OLE_INIT_FAILED);
		return FALSE;
	}

	EnableTaskbarInteraction(FALSE);

	// Settings are stored under HKEY_CURRENT_USER\Software\RibbonPDF
	SetRegistryKey(kRegistryKey);
	LoadStdProfileSettings(4);  // recent files
	m_bSmoothScrolling = GetProfileInt(kSettingsSection, _T("SmoothScrolling"), TRUE);
	m_bSmoothZoom = GetProfileInt(kSettingsSection, _T("SmoothZoom"), TRUE);
	m_bNightMode = GetProfileInt(kSettingsSection, _T("NightMode"), FALSE);
	m_bFastRendering = GetProfileInt(kSettingsSection, _T("FastRendering"), FALSE);
	m_nTextFont = (std::max)(0, static_cast<int>(GetProfileInt(kSettingsSection, _T("TextFont"), 0)));
	const int nTextSize = GetProfileInt(kSettingsSection, _T("TextSize"), 120);    // tenths of a point
	if (nTextSize >= 40 && nTextSize <= 4000)
		m_fTextSize = nTextSize / 10.0f;
	m_clrText = static_cast<COLORREF>(GetProfileInt(kSettingsSection, _T("TextColor"), RGB(0, 0, 0))) & 0xFFFFFF;
	m_printOptions.Load(this, kSettingsSection);
	m_nPageLayout = GetProfileInt(kSettingsSection, _T("PageLayout"), kContinuous);
	if (m_nPageLayout < kContinuous || m_nPageLayout > kTwoPages)
		m_nPageLayout = kContinuous;
	const int nPageCacheMB = GetProfileInt(kSettingsSection, _T("PageCacheMB"), kDefaultPageCacheMB);
	if (std::find(std::begin(kPageCacheSizesMB), std::end(kPageCacheSizesMB), nPageCacheMB) != std::end(kPageCacheSizesMB))
		m_nPageCacheMB = nPageCacheMB;

	InitContextMenuManager();
	InitShellManager();
	InitKeyboardManager();

	InitTooltipManager();
	CMFCToolTipInfo ttParams;
	ttParams.m_bVislManagerTheme = TRUE;
	theApp.GetTooltipManager()->SetTooltipParams(AFX_TOOLTIP_TYPE_ALL,
		RUNTIME_CLASS(CMFCToolTipCtrl), &ttParams);

	CSingleDocTemplate* pDocTemplate = new CSingleDocTemplate(
		IDR_MAINFRAME,
		RUNTIME_CLASS(CRibbonPDFDoc),
		RUNTIME_CLASS(CMainFrame),       // main SDI frame window
		RUNTIME_CLASS(CRibbonPDFView));
	AddDocTemplate(pDocTemplate);

	// Parse command line for standard shell commands, DDE, file open
	CCommandLineInfo cmdInfo;
	ParseCommandLine(cmdInfo);

	// The program does not register file types itself (RegisterShellFileTypes() is not
	// called): the .pdf association is set up by the installer or by the user.
	EnableShellOpen();

	// Returns FALSE if the program was started with /Register or /Unregister; /Unregister
	// deletes the program's settings
	if (!ProcessShellCommand(cmdInfo))
		return FALSE;

	m_pMainWnd->ShowWindow(SW_SHOW);
	m_pMainWnd->UpdateWindow();
	m_pMainWnd->DragAcceptFiles();
	return TRUE;
}

int CRibbonPDFApp::ExitInstance()
{
	// The document (and with it all PDFium objects) is destroyed together with the main frame
	FPDF_DestroyLibrary();
	AfxOleTerm(FALSE);

	return CWinAppEx::ExitInstance();
}

// Called by CWinApp::InitInstance(), before the settings can be read the usual way.
// The English resources are built into the program, the Russian ones are in a DLL next to it.
HINSTANCE CRibbonPDFApp::LoadAppLangResourceDLL()
{
	CString strKey;
	strKey.Format(_T("Software\\%s\\%s\\%s"), kRegistryKey, m_pszAppName, kSettingsSection);
	HKEY hKey = nullptr;
	DWORD dwLanguage = kLanguageAuto;
	if (::RegOpenKeyEx(HKEY_CURRENT_USER, strKey, 0, KEY_QUERY_VALUE, &hKey) == ERROR_SUCCESS)
	{
		DWORD dwType = 0, cbValue = sizeof(dwLanguage);
		if (::RegQueryValueEx(hKey, kLanguageValue, nullptr, &dwType, reinterpret_cast<LPBYTE>(&dwLanguage), &cbValue)
				!= ERROR_SUCCESS || dwType != REG_DWORD || dwLanguage > kLanguageRussian)
			dwLanguage = kLanguageAuto;
		::RegCloseKey(hKey);
	}
	m_nLanguage = static_cast<int>(dwLanguage);

	switch (m_nLanguage)
	{
	case kLanguageEnglish:
		return nullptr;
	case kLanguageRussian:
	{
		TCHAR szPath[MAX_PATH];
		const DWORD cchPath = ::GetModuleFileName(m_hInstance, szPath, MAX_PATH);
		if (cchPath == 0 || cchPath == MAX_PATH || !::PathRemoveFileSpec(szPath)
			|| !::PathAppend(szPath, kRussianResourceDll))
			return nullptr;
		return ::LoadLibraryEx(szPath, nullptr, LOAD_LIBRARY_AS_DATAFILE);   // English if it is missing
	}
	default:
		// The Windows interface language picks RibbonPDF<language>.dll, e.g. RibbonPDFRUS.dll
		return CWinAppEx::LoadAppLangResourceDLL();
	}
}

void CRibbonPDFApp::SetTextStyle(int nFont, float fSize, COLORREF color)
{
	m_nTextFont = nFont;
	m_fTextSize = fSize;
	m_clrText = color;
	WriteProfileInt(kSettingsSection, _T("TextFont"), nFont);
	WriteProfileInt(kSettingsSection, _T("TextSize"), static_cast<int>(fSize * 10 + 0.5f));
	WriteProfileInt(kSettingsSection, _T("TextColor"), static_cast<int>(color));
}

void CRibbonPDFApp::SetLanguage(int nLanguage)
{
	m_nLanguage = nLanguage;
	WriteProfileInt(kSettingsSection, kLanguageValue, nLanguage);
}

void CRibbonPDFApp::PreLoadState()
{
	BOOL bNameValid;
	CString strName;
	bNameValid = strName.LoadString(IDS_EDIT_MENU);
	ASSERT(bNameValid);
	GetContextMenuManager()->AddMenu(strName, IDR_POPUP_EDIT);
}

// CRibbonPDFApp settings

void CRibbonPDFApp::OnViewSmoothScrolling()
{
	m_bSmoothScrolling = !m_bSmoothScrolling;
	WriteProfileInt(kSettingsSection, _T("SmoothScrolling"), m_bSmoothScrolling);
}

void CRibbonPDFApp::OnUpdateViewSmoothScrolling(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_bSmoothScrolling);
}

void CRibbonPDFApp::OnViewSmoothZoom()
{
	m_bSmoothZoom = !m_bSmoothZoom;
	WriteProfileInt(kSettingsSection, _T("SmoothZoom"), m_bSmoothZoom);
}

void CRibbonPDFApp::OnUpdateViewSmoothZoom(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_bSmoothZoom);
}

void CRibbonPDFApp::SetPageCacheSize(int nMegabytes)
{
	m_nPageCacheMB = nMegabytes;
	WriteProfileInt(kSettingsSection, _T("PageCacheMB"), nMegabytes);
}

void CRibbonPDFApp::SetNightMode(BOOL bNightMode)
{
	m_bNightMode = bNightMode;
	WriteProfileInt(kSettingsSection, _T("NightMode"), bNightMode);
}

void CRibbonPDFApp::SetFastRendering(BOOL bFastRendering)
{
	m_bFastRendering = bFastRendering;
	WriteProfileInt(kSettingsSection, _T("FastRendering"), bFastRendering);
}

void CRibbonPDFApp::SetPageLayout(int nLayout)
{
	m_nPageLayout = nLayout;
	WriteProfileInt(kSettingsSection, _T("PageLayout"), nLayout);
}

// "Fit to Paper" and "Actual Size" in the Print menu also switch to one page per sheet
void CRibbonPDFApp::OnFilePrintFit()
{
	CPrintOptions options = m_printOptions;
	options.nLayout = CPrintOptions::kSingle;
	options.bFit = TRUE;
	SetPrintOptions(options);
}

void CRibbonPDFApp::OnUpdateFilePrintFit(CCmdUI* pCmdUI)
{
	pCmdUI->SetRadio(m_printOptions.nLayout == CPrintOptions::kSingle && m_printOptions.bFit);
}

void CRibbonPDFApp::OnFilePrintActual()
{
	CPrintOptions options = m_printOptions;
	options.nLayout = CPrintOptions::kSingle;
	options.bFit = FALSE;
	SetPrintOptions(options);
}

void CRibbonPDFApp::OnUpdateFilePrintActual(CCmdUI* pCmdUI)
{
	pCmdUI->SetRadio(m_printOptions.nLayout == CPrintOptions::kSingle && !m_printOptions.bFit);
}

void CRibbonPDFApp::SetPrintOptions(const CPrintOptions& options)
{
	m_printOptions = options;
	m_printOptions.Save(this, kSettingsSection);
}

HRESULT CRibbonPDFApp::DoPrintDialogEx(PRINTDLGEX* pPD)
{
	UpdatePrinterSelection(FALSE);
	pPD->hDevMode = m_hDevMode;
	pPD->hDevNames = m_hDevNames;
	const HRESULT hr = ::PrintDlgEx(pPD);

	// The dialog may have replaced the handles; they stay the program's printer settings
	m_hDevMode = pPD->hDevMode;
	m_hDevNames = pPD->hDevNames;
	return hr;
}


// CAboutDlg dialog used for App About

class CAboutDlg : public CDialogEx
{
public:
	CAboutDlg() noexcept;

// Dialog Data
#ifdef AFX_DESIGN_TIME
	enum { IDD = IDD_ABOUTBOX };
#endif

protected:
	virtual BOOL OnInitDialog();
	DECLARE_MESSAGE_MAP()
};

CAboutDlg::CAboutDlg() noexcept : CDialogEx(IDD_ABOUTBOX)
{
}

BOOL CAboutDlg::OnInitDialog()
{
	CDialogEx::OnInitDialog();

	// The version comes from the VERSIONINFO resource, so it is written in one place only
	TCHAR szExe[MAX_PATH];
	DWORD dwHandle = 0;
	const DWORD cbInfo = ::GetModuleFileName(nullptr, szExe, MAX_PATH) ? ::GetFileVersionInfoSize(szExe, &dwHandle) : 0;
	std::vector<BYTE> info(cbInfo);
	VS_FIXEDFILEINFO* pFixed = nullptr;
	UINT cbFixed = 0;
	if (cbInfo != 0 && ::GetFileVersionInfo(szExe, 0, cbInfo, info.data())
		&& ::VerQueryValue(info.data(), _T("\\"), reinterpret_cast<void**>(&pFixed), &cbFixed) && pFixed != nullptr)
	{
		CString strFormat, strVersion;
		VERIFY(strFormat.LoadString(IDS_ABOUT_VERSION));
		strVersion.Format(strFormat, HIWORD(pFixed->dwFileVersionMS), LOWORD(pFixed->dwFileVersionMS),
			HIWORD(pFixed->dwFileVersionLS));
		SetDlgItemText(IDC_ABOUT_VERSION, strVersion);
	}
	return TRUE;
}

BEGIN_MESSAGE_MAP(CAboutDlg, CDialogEx)
END_MESSAGE_MAP()

void CRibbonPDFApp::OnAppAbout()
{
	CAboutDlg aboutDlg;
	aboutDlg.DoModal();
}
