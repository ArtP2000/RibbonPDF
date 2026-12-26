// RibbonPDF - a PDF reader
// Copyright (C) 2026 ArtP2000
// Licensed under the MIT License (see LICENSE).

// PageBitmapCache.cpp : implementation of the CPageBitmapCache class
//

#include "pch.h"
#include "framework.h"
#include "PageBitmapCache.h"

#include <cstdlib>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif


// CPageBitmapCache::Tile

CPageBitmapCache::Tile::Tile(int nPageIndex, CSize sizePageAtRender, int nRotationSteps, const CRect& rcRendered,
	HBITMAP hBmp, size_t cbBitmap)
	: nPage(nPageIndex)
	, sizePage(sizePageAtRender)
	, nRotation(nRotationSteps)
	, rcArea(rcRendered)
	, hBitmap(hBmp)
	, cbSize(cbBitmap)
{
}

CPageBitmapCache::Tile::~Tile()
{
	::DeleteObject(hBitmap);
}


// CPageBitmapCache

CPageBitmapCache::CPageBitmapCache(size_t cbLimit)
	: m_cbTotal(0)
	, m_cbLimit(cbLimit)
{
}

const CPageBitmapCache::Tile* CPageBitmapCache::FindExact(int nPage, CSize sizePage, int nRotation, const CRect& rcArea)
{
	for (auto it = m_tiles.begin(); it != m_tiles.end(); ++it)
	{
		if (it->nPage == nPage && it->sizePage == sizePage && it->nRotation == nRotation)
		{
			CRect rcCommon;
			rcCommon.IntersectRect(it->rcArea, rcArea);
			if (rcCommon == rcArea)
			{
				m_tiles.splice(m_tiles.begin(), m_tiles, it);
				return &m_tiles.front();
			}
		}
	}
	return nullptr;
}

const CPageBitmapCache::Tile* CPageBitmapCache::FindNearest(int nPage, CSize sizePage, int nRotation)
{
	const Tile* pBest = nullptr;
	for (const Tile& tile : m_tiles)
	{
		if (tile.nPage == nPage && tile.nRotation == nRotation
			&& (pBest == nullptr || std::abs(tile.sizePage.cx - sizePage.cx) < std::abs(pBest->sizePage.cx - sizePage.cx)))
		{
			pBest = &tile;
		}
	}
	return pBest;
}

const CPageBitmapCache::Tile* CPageBitmapCache::Add(int nPage, CSize sizePage, int nRotation, const CRect& rcArea, HBITMAP hBitmap)
{
	const size_t cbSize = static_cast<size_t>(rcArea.Width()) * rcArea.Height() * 4;
	m_tiles.emplace_front(nPage, sizePage, nRotation, rcArea, hBitmap, cbSize);
	m_cbTotal += cbSize;
	Trim();
	return &m_tiles.front();
}

void CPageBitmapCache::SetLimit(size_t cbLimit)
{
	m_cbLimit = cbLimit;
	Trim();
}

void CPageBitmapCache::Trim()
{
	// Never drop the most recent tile, even if it alone is over the limit:
	// it is the one being drawn
	while (m_cbTotal > m_cbLimit && m_tiles.size() > 1)
	{
		m_cbTotal -= m_tiles.back().cbSize;
		m_tiles.pop_back();
	}
}

void CPageBitmapCache::RemovePage(int nPage)
{
	for (auto it = m_tiles.begin(); it != m_tiles.end();)
	{
		if (it->nPage == nPage)
		{
			m_cbTotal -= it->cbSize;
			it = m_tiles.erase(it);
		}
		else
		{
			++it;
		}
	}
}

void CPageBitmapCache::Clear()
{
	m_tiles.clear();
	m_cbTotal = 0;
}
