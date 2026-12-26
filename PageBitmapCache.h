// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// PageBitmapCache.h : interface of the CPageBitmapCache class
//

#pragma once

#include <list>


// Keeps rendered parts of pages as DIB sections, so that scrolling only copies pixels
// and zooming can show a stretched old bitmap until the new one is rendered.
// The least recently used bitmaps are dropped when the memory limit is exceeded.

class CPageBitmapCache
{
public:
	struct Tile
	{
		Tile(int nPageIndex, CSize sizePage, int nRotationSteps, const CRect& rcRendered, HBITMAP hBmp, size_t cbBitmap);
		~Tile();
		Tile(const Tile&) = delete;
		Tile& operator=(const Tile&) = delete;

		int nPage;
		CSize sizePage;     // page size in pixels the tile was rendered at
		int nRotation;
		CRect rcArea;       // rendered part, in pixels relative to the page's top left corner
		HBITMAP hBitmap;
		size_t cbSize;
	};

	explicit CPageBitmapCache(size_t cbLimit);

	// A tile rendered at exactly this size and rotation that contains rcArea
	const Tile* FindExact(int nPage, CSize sizePage, int nRotation, const CRect& rcArea);
	// Any tile of the page with this rotation, preferring the size closest to sizePage
	const Tile* FindNearest(int nPage, CSize sizePage, int nRotation);
	// Takes ownership of hBitmap
	const Tile* Add(int nPage, CSize sizePage, int nRotation, const CRect& rcArea, HBITMAP hBitmap);

	void RemovePage(int nPage);
	void Clear();
	void SetLimit(size_t cbLimit);  // drops the oldest tiles if they no longer fit

private:
	void Trim();

	std::list<Tile> m_tiles;    // most recently used first
	size_t m_cbTotal;
	size_t m_cbLimit;
};
