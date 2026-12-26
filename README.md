# RibbonPDF

[Русский](README-ru.md)

RibbonPDF is a Windows application for viewing, printing, and annotating PDFs. Its ribbon interface is written in C++ with MFC, and PDFium renders the pages. The interface is available in English and Russian.

![RibbonPDF displaying an open PDF and the page thumbnail pane](images/screenshot.png)

## Features

- Single-page, continuous, and two-page layouts. Fit to width or page, rotate pages, and switch to full-screen or night mode.
- Navigate by page thumbnails and PDF bookmarks, find text, and copy it to the clipboard.
- Highlight, underline, or strike out text, add notes and text annotations, and save changes to a PDF using **Save As**.
- View document properties, save attachments, and open password-protected PDFs.
- Preview documents before printing and print at actual size or scaled to fit the paper.

## System requirements

| Build | Windows version |
| --- | --- |
| x86 (32-bit) | Windows XP or later |
| x64 (64-bit) | 64-bit Windows Vista or later |

Use the x86 build on 64-bit Windows XP.

## Build from source

Install Visual Studio 2019 with the **Desktop development with C++** workload, MSVC v142 and MFC components for x86 and x64, the Windows 10 SDK, and NuGet. The `PDFium/` directory contains the headers, import libraries, and prebuilt DLLs.

Open [`RibbonPDF.sln`](RibbonPDF.sln) in Visual Studio, restore the packages listed in [`packages.config`](packages.config) from `nuget.org`, and build the solution in the `Release` configuration for `x86` or `x64`.

You can run the same steps from a Developer Command Prompt for Visual Studio in the project root.

```bat
msbuild RibbonPDF.sln /t:Restore /p:RestorePackagesConfig=true
msbuild RibbonPDF.sln /m /p:Configuration=Release /p:Platform=x86
msbuild RibbonPDF.sln /m /p:Configuration=Release /p:Platform=x64
```

Run `RibbonPDF.exe` from `Release\` for x86 or `x64\Release\` for x64. Keep the DLLs in the same folder as the executable. `RibbonPDFRUS.dll` contains the Russian interface resources.

## Build the installer

Build both platforms in the `Release` configuration and run NSIS 3 from the project root.

```bat
makensis installer\RibbonPDF.nsi
```

If `makensis` is missing from `PATH`, use the full path to `makensis.exe`. NSIS writes `RibbonPDF-<version>-setup.exe` to `installer\`. The installer includes both builds and selects x64 on 64-bit Windows Vista or later. It selects x86 on Windows XP, including the 64-bit edition.

## License

The RibbonPDF source code is available under the [MIT License](LICENSE). See [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt) for information on third-party components. The [PDFium directory](PDFium/) contains the license texts for PDFium and its bundled libraries.
