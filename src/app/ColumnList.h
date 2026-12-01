// Copyright 2026, Ian Dumych, idumych@gmail.com.
// SPDX-License-Identifier: MIT
//
// A BColumnListView whose last column ends at the list's right edge, so no empty
// heading shows after it, and so needs no horizontal scroll bar. (The empty strip on
// the left stays: BColumnListView keeps a fixed margin there for nested rows'
// triangles, whatever SetLatchWidth() says.)
#pragma once

#include <ColumnListView.h>

#include <algorithm>
#include <math.h>


class ColumnList : public BColumnListView {
public:
	ColumnList(const char* name)
		: BColumnListView(name, B_NAVIGABLE, B_FANCY_BORDER, false)
	{
		SetSelectionMode(B_SINGLE_SELECTION_LIST);
	}

	void FrameResized(float width, float height) override
	{
		BColumnListView::FrameResized(width, height);
		FitLastColumn();
	}

	void FitLastColumn()
	{
		// as BColumnListView lays the titles out: the left margin, then each column
		// and a 1 pixel line
		BColumn* last = nullptr;
		float left = LatchWidth();
		for (int32 i = 0; i < CountColumns(); i++) {
			BColumn* column = ColumnAt(i);
			if (!column->IsVisible())
				continue;
			if (last != nullptr)
				left += last->Width() + 1;
			last = column;
		}
		if (last == nullptr)
			return;
		last->SetWidth(std::max(last->MinWidth(),
			floorf(ScrollView()->Bounds().Width() - left)));
		for (int32 i = 0; i < CountChildren(); i++)
			ChildAt(i)->Invalidate();
	}
};
