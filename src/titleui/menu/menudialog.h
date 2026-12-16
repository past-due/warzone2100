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

#ifndef __INCLUDED_SRC_TITLEUI_MENU_MENUDIALOG_H__
#define __INCLUDED_SRC_TITLEUI_MENU_MENUDIALOG_H__

/**
 * The menus' dialogs: a confirmation (a title, a message and two buttons) over a scrim, in the skin's dialog frame.
 * Esc or Cancel cancels, Enter confirms, Left and Right (or Tab) move between the buttons (and the link, if any).
 */

#include "menuwidgets.h"

struct MenuConfirmDialog
{
	WzString title;
	WzString message;
	WzString confirmLabel;
	WzString cancelLabel;
	/// The confirm button as a Danger button (deleting, quitting)
	bool destructive = false;
	/// Both buttons alike, starting on Cancel: a choice the dialog mustn't steer
	bool neutral = false;
	/// Nothing has the focus at first (ex. a consent question): Enter does nothing until a button has it, and the first
	/// arrow or Tab puts it on Cancel
	bool focusNothing = false;
	/// An icon in a tile beside the title, and a second line under the title (ex. a version)
	nonstd::optional<MenuIcon> icon;
	WzString subtitle;
	/// A note after the message (or in its place): a small line, or a box, with an info icon
	enum class NoteStyle
	{
		Footnote,
		Callout,
	};
	WzString note;
	NoteStyle noteStyle = NoteStyle::Footnote;
	/// An optional link left of the buttons (ex. "Privacy policy"), quieter than the buttons: runs onLink, and the
	/// dialog stays open
	WzString linkLabel;
	std::function<void ()> onLink;
	std::function<void ()> onConfirm;
	std::function<void ()> onCancel;
};

/// Shows the dialog over the current screen (it closes itself). Returns its overlay screen, to close it early
std::shared_ptr<W_SCREEN> menuShowConfirmDialog(const MenuConfirmDialog &dialog, const std::shared_ptr<W_SCREEN> &over = nullptr);
void menuCloseDialog(const std::shared_ptr<W_SCREEN> &dialogScreen);

#endif // __INCLUDED_SRC_TITLEUI_MENU_MENUDIALOG_H__
