// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/

package net.wz2100.warzone2100;

import android.annotation.TargetApi;
import android.content.Context;
import android.graphics.Insets;
import android.os.Build;
import android.view.RoundedCorner;
import android.view.View;
import android.view.WindowInsets;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

/**
 * SDL's view, with a safe area for the game's layout that leaves out the system gesture strips.
 *
 * SDL counts the system bars, both kinds of gesture strip, tappable elements and the display cutout. With
 * gesture navigation the strips run along every edge, so the HUD would be pushed in on every side of every
 * such phone. Here the safe area is the display cutout, the system bars and tappable elements while they're
 * shown, and an allowance for rounded corners.
 *
 * It also notes the on-screen keyboard's height (the game is full screen, so the keyboard covers it instead of
 * resizing it).
 */
class WZ2100Surface extends SDLSurface {
	// The on-screen keyboard's height in pixels: 0 while hidden, -1 if Android can't tell (Android 10).
	// Read on the game's thread.
	static volatile int imeInsetBottom = -1;

	WZ2100Surface(Context context) {
		super(context);
	}

	@Override
	public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
		// SDL's handling first (its on-screen keyboard tracking), then the safe area replaces the one it reported
		WindowInsets result = super.onApplyWindowInsets(v, insets);
		if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
			reportSafeArea(insets);
			imeInsetBottom = imeHeight(insets);
		}
		return result;
	}

	@TargetApi(30)
	private static int imeHeight(WindowInsets insets) {
		return insets.isVisible(WindowInsets.Type.ime()) ? insets.getInsets(WindowInsets.Type.ime()).bottom : 0;
	}

	@TargetApi(30)
	private static void reportSafeArea(WindowInsets insets) {
		// Bars hidden in immersive mode only cover the game for a moment after a swipe in from the edge
		int types = WindowInsets.Type.displayCutout();
		for (int bars : new int[] { WindowInsets.Type.statusBars(), WindowInsets.Type.navigationBars(),
				WindowInsets.Type.captionBar() }) {
			if (insets.isVisible(bars)) {
				types |= bars | WindowInsets.Type.tappableElement();
			}
		}
		Insets shown = insets.getInsets(types);
		int left = shown.left;
		int top = shown.top;
		int right = shown.right;
		int bottom = shown.bottom;
		if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
			int topLeft = cornerInset(insets, RoundedCorner.POSITION_TOP_LEFT);
			int topRight = cornerInset(insets, RoundedCorner.POSITION_TOP_RIGHT);
			int bottomLeft = cornerInset(insets, RoundedCorner.POSITION_BOTTOM_LEFT);
			int bottomRight = cornerInset(insets, RoundedCorner.POSITION_BOTTOM_RIGHT);
			left = Math.max(left, Math.max(topLeft, bottomLeft));
			top = Math.max(top, Math.max(topLeft, topRight));
			right = Math.max(right, Math.max(topRight, bottomRight));
			bottom = Math.max(bottom, Math.max(bottomLeft, bottomRight));
		}
		SDLActivity.onNativeInsetsChanged(left, right, top, bottom);
	}

	/**
	 * How far from both its edges a square element in a rounded corner keeps its own corner inside the curve:
	 * the radius times (1 - 1/sqrt(2)), about 0.3.
	 */
	@TargetApi(31)
	private static int cornerInset(WindowInsets insets, int position) {
		RoundedCorner corner = insets.getRoundedCorner(position);
		return (corner == null) ? 0 : (int) Math.ceil(corner.getRadius() * (1.0 - Math.sqrt(0.5)));
	}
}
