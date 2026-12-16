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

#include "menudialog.h"
#include "menulayout.h"

#include "lib/framework/input.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/widget/form.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{

/// A dialog's link: small, underlined text in the labels' color (so it doesn't read as a third button)
class MenuDialogLink : public MenuControl
{
public:
	explicit MenuDialogLink(const WzString &text)
	{
		label.setText(text);
	}

	int32_t idealWidth() override
	{
		return label.naturalWidth(currentMenuSkin()) + 2 * padX();
	}

	void display(int xOffset, int yOffset) override
	{
		MenuSkin &skin = currentMenuSkin();
		const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
		const MenuState state = menuState();
		const PIELIGHT colour = (state.hover || state.pressed || state.focused) ? skin.colors().text2 : skin.colors().label;
		const WzRect textRect(rect.x() + padX(), rect.y(), std::max(0, rect.width() - 2 * padX()), rect.height());
		label.drawLeft(skin, textRect, colour);
		// The underline, a little under the text's ink (centered in the rectangle)
		const int textH = label.lineSize(skin);
		const int underlineY = rect.y() + rect.height() / 2 + textH * 2 / 5;
		const int textW = std::min(label.naturalWidth(skin), textRect.width());
		pie_BoxFill(textRect.x(), underlineY, textRect.x() + textW, underlineY + 1, colour);
		drawFocus(rect);
	}

private:
	int padX() const { return std::max(2, currentMenuSkin().metrics().buttonPadX / 3); }

	MenuText label{MenuFont::Small};
};

class MenuDialogPanel : public WIDGET
{
public:
	void initialize(const MenuConfirmDialog &spec, const std::weak_ptr<W_SCREEN> &screen);
	void run(W_CONTEXT *psContext) override;
	void display(int xOffset, int yOffset) override;
	void geometryChanged() override;
	void layOut();
	void finish(bool confirmed);

private:
	// The header's geometry, and the note's (in the panel)
	struct Geometry
	{
		WzRect iconTile;
		WzRect titleRect;
		WzRect subtitleRect;
		WzRect noteBox;		///< a callout's box
		WzRect noteIcon;
	};

	MenuText title{MenuFont::Title};
	MenuText subtitle{MenuFont::Small};
	nonstd::optional<MenuIcon> icon;
	MenuConfirmDialog::NoteStyle noteStyle = MenuConfirmDialog::NoteStyle::Footnote;
	Geometry geometry;
	std::shared_ptr<MenuParagraph> message;
	std::shared_ptr<MenuParagraph> note;
	std::shared_ptr<MenuButton> confirm;
	std::shared_ptr<MenuButton> cancel;
	std::shared_ptr<MenuDialogLink> link;
	std::function<void ()> onConfirm;
	std::function<void ()> onCancel;
	std::function<void ()> onLink;
	std::weak_ptr<W_SCREEN> screen;
	uint32_t skinGeneration = UINT32_MAX;
	bool done = false;
};

void MenuDialogPanel::initialize(const MenuConfirmDialog &spec, const std::weak_ptr<W_SCREEN> &dialogScreen)
{
	screen = dialogScreen;
	onConfirm = spec.onConfirm;
	onCancel = spec.onCancel;
	title.setText(spec.title);
	subtitle.setText(spec.subtitle);
	icon = spec.icon;
	if (!spec.message.isEmpty())
	{
		message = MenuParagraph::make(spec.message, MenuFont::Body, true);
		attach(message);
	}
	if (!spec.note.isEmpty())
	{
		noteStyle = spec.noteStyle;
		const bool callout = noteStyle == MenuConfirmDialog::NoteStyle::Callout;
		note = MenuParagraph::make(spec.note, callout ? MenuFont::Body : MenuFont::Small, true);
		attach(note);
	}
	const MenuButtonKind confirmKind = spec.neutral ? MenuButtonKind::Secondary : spec.destructive ? MenuButtonKind::Danger : MenuButtonKind::Primary;
	confirm = MenuButton::make(spec.confirmLabel.isEmpty() ? WzString(_("OK")) : spec.confirmLabel, confirmKind);
	cancel = MenuButton::make(spec.cancelLabel.isEmpty() ? WzString(_("Cancel")) : spec.cancelLabel, MenuButtonKind::Secondary);
	std::weak_ptr<MenuDialogPanel> weakSelf = std::static_pointer_cast<MenuDialogPanel>(shared_from_this());
	confirm->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->finish(true);
		}
	});
	cancel->setOnClick([weakSelf](MenuControl &) {
		if (auto self = weakSelf.lock())
		{
			self->finish(false);
		}
	});
	attach(cancel);
	attach(confirm);
	if (!spec.linkLabel.isEmpty() && spec.onLink)
	{
		onLink = spec.onLink;
		link = std::make_shared<MenuDialogLink>(spec.linkLabel);
		link->setOnClick([weakSelf](MenuControl &) {
			if (auto self = weakSelf.lock())
			{
				self->onLink();
			}
		});
		attach(link);
	}
	// (a destructive or neutral confirmation starts on Cancel)
	if (!spec.focusNothing)
	{
		(spec.destructive || spec.neutral ? cancel : confirm)->setFocused(true);
	}
	layOut();
}

void MenuDialogPanel::finish(bool confirmed)
{
	if (done)
	{
		return;
	}
	done = true;
	auto handler = confirmed ? onConfirm : onCancel;
	auto dialogScreen = screen;
	widgScheduleTask([handler, dialogScreen]() {
		menuCloseDialog(dialogScreen.lock());
		if (handler)
		{
			handler();
		}
	});
}

void MenuDialogPanel::layOut()
{
	MenuSkin &skin = currentMenuSkin();
	const MenuMetrics &m = skin.metrics();
	const MenuLayout &layout = MenuLayout::current();
	const auto px = [&m](float value) { return static_cast<int>(std::lround(value * m.scale)); };
	const bool compact = skin.size() == MenuSize::Compact;
	const int w = std::min(layout.area().width(), px(420) + (compact ? 118 : 40));
	const int padX = m.panelPadX + px(12);
	const int padTop = m.panelPadTop + px(12);
	const int padBottom = m.panelPadBottom + px(12);
	const int innerW = w - 2 * padX;
	const int buttonH = m.buttonHeight;

	// The header: the title, or an icon tile beside the title and the subtitle
	const int titleH = iV_GetTextLineSize(skin.font(MenuFont::Title));
	const int subtitleH = subtitle.empty() ? 0 : iV_GetTextLineSize(skin.font(MenuFont::Small));
	const int subtitleGap = subtitle.empty() ? 0 : px(3);
	const int textH = titleH + subtitleGap + subtitleH;
	const int tile = icon.has_value() ? px(54) : 0;
	const int headerH = std::max(tile, textH);
	const int textX = padX + (icon.has_value() ? tile + px(16) : 0);
	const int textY = padTop + (headerH - textH) / 2;
	geometry = Geometry();
	if (icon.has_value())
	{
		geometry.iconTile = WzRect(padX, padTop + (headerH - tile) / 2, tile, tile);
	}
	geometry.titleRect = WzRect(textX, textY, w - padX - textX, titleH);
	geometry.subtitleRect = WzRect(textX, textY + titleH + subtitleGap, w - padX - textX, subtitleH);
	int y = padTop + headerH + (icon.has_value() ? px(19) : px(16));

	if (message)
	{
		message->setGeometry(padX, y, innerW, 10);
		const int messageH = message->idealHeight();
		message->setGeometry(padX, y, innerW, messageH);
		y += messageH + px(13);
	}
	if (note)
	{
		const bool callout = noteStyle == MenuConfirmDialog::NoteStyle::Callout;
		// (a footnote in the labels' color, so it reads as an aside)
		note->setColour(callout ? nonstd::optional<PIELIGHT>() : nonstd::optional<PIELIGHT>(skin.colors().label));
		const int iconSide = callout ? px(22) : px(19);
		const int boxPadX = callout ? px(17) : 0;
		const int boxPadY = callout ? px(14) : 0;
		const int iconGap = callout ? px(13) : px(10);
		const int noteX = padX + boxPadX + iconSide + iconGap;
		const int noteW = std::max(0, w - padX - boxPadX - noteX);
		note->setGeometry(noteX, y + boxPadY, noteW, 10);
		const int noteH = note->idealHeight();
		note->setGeometry(noteX, y + boxPadY, noteW, noteH);
		const int firstLine = iV_GetTextLineSize(skin.font(callout ? MenuFont::Body : MenuFont::Small));
		geometry.noteIcon = WzRect(padX + boxPadX, y + boxPadY + (firstLine - iconSide) / 2, iconSide, iconSide);
		if (callout)
		{
			geometry.noteBox = WzRect(padX, y, innerW, noteH + 2 * boxPadY);
		}
		y += noteH + 2 * boxPadY + px(13);
	}
	// (the last gap is replaced by the one above the buttons)
	if (message || note)
	{
		y -= px(13);
	}
	y += px(32);

	const int h = std::min(layout.area().height(), y + buttonH + padBottom);
	setGeometry(layout.dialogX(w), layout.dialogY(h), w, h);
	int x = w - padX;
	for (auto &button : {confirm, cancel})
	{
		const int bw = std::min(std::max(button->idealWidth(), px(96)), innerW / 2 - m.gap);
		button->setGeometry(x - bw, h - padBottom - buttonH, bw, buttonH);
		x -= bw + m.gap;
	}
	if (link)
	{
		link->setGeometry(padX, h - padBottom - buttonH, std::max(0, std::min(link->idealWidth(), x - padX)), buttonH);
	}
	skinGeneration = skin.generation();
}

void MenuDialogPanel::geometryChanged()
{
}

void MenuDialogPanel::run(W_CONTEXT *)
{
	if (currentMenuSkin().generation() != skinGeneration)
	{
		layOut();
	}
	if (keyPressed(KEY_RETURN) || keyPressed(KEY_KPENTER) || keyPressed(KEY_SPACE))
	{
		inputLoseFocus();
		if (link && link->isFocused())
		{
			onLink();
		}
		else if (confirm->isFocused() || cancel->isFocused())
		{
			finish(confirm->isFocused());
		}
	}
	else if (keyPressed(KEY_LEFTARROW) || keyPressed(KEY_RIGHTARROW) || keyPressed(KEY_TAB))
	{
		// (in the order they're shown: the link, Cancel, Confirm)
		std::vector<std::shared_ptr<MenuControl>> order;
		if (link)
		{
			order.push_back(link);
		}
		order.push_back(cancel);
		order.push_back(confirm);
		nonstd::optional<size_t> focused;
		for (size_t i = 0; i < order.size(); ++i)
		{
			if (order[i]->isFocused())
			{
				focused = i;
			}
		}
		// (with nothing focused yet, the first press goes to Cancel)
		const size_t cancelIndex = link ? 1 : 0;
		const size_t next = !focused.has_value() ? cancelIndex
			: (keyPressed(KEY_LEFTARROW)) ? (focused.value() + order.size() - 1) % order.size() : (focused.value() + 1) % order.size();
		for (size_t i = 0; i < order.size(); ++i)
		{
			order[i]->setFocused(i == next);
		}
	}
}

void MenuDialogPanel::display(int xOffset, int yOffset)
{
	MenuSkin &skin = currentMenuSkin();
	const WzRect rect(xOffset + x(), yOffset + y(), width(), height());
	skin.drawDialogFrame(rect, MenuShapeKind::Card);
	const auto at = [&rect](const WzRect &r) { return WzRect(rect.x() + r.x(), rect.y() + r.y(), r.width(), r.height()); };
	if (icon.has_value())
	{
		const WzRect tile = at(geometry.iconTile);
		skin.drawCard(tile, skin.colors().lit, skin.colors().litBorder);
		const int side = tile.width() * 18 / 34;
		skin.drawIcon(icon.value(), WzRect(tile.x() + (tile.width() - side) / 2, tile.y() + (tile.height() - side) / 2, side, side), skin.colors().accent);
	}
	title.drawLeft(skin, at(geometry.titleRect), skin.colors().text);
	if (!subtitle.empty())
	{
		subtitle.drawLeft(skin, at(geometry.subtitleRect), skin.colors().text2);
	}
	if (note)
	{
		const bool callout = noteStyle == MenuConfirmDialog::NoteStyle::Callout;
		if (callout)
		{
			skin.drawCard(at(geometry.noteBox), skin.colors().well, skin.colors().divider);
		}
		skin.drawIcon(MenuIcon::Info, at(geometry.noteIcon), callout ? skin.colors().accent : skin.colors().label);
	}
}

}

std::shared_ptr<W_SCREEN> menuShowConfirmDialog(const MenuConfirmDialog &spec, const std::shared_ptr<W_SCREEN> &over)
{
	auto dialogScreen = W_SCREEN::make();
	auto scrim = W_FULLSCREENOVERLAY_CLICKFORM::make();
	scrim->backgroundColor = currentMenuSkin().colors().scrim;
	// (the dialog handles its own keys)
	scrim->swallowsInput = false;
	scrim->setCalcLayout([](WIDGET *psWidget) {
		psWidget->setGeometry(0, 0, static_cast<int>(pie_GetVideoBufferWidth()), static_cast<int>(pie_GetVideoBufferHeight()));
	});
	dialogScreen->psForm->attach(scrim);
	auto panel = std::make_shared<MenuDialogPanel>();
	scrim->attach(panel);
	std::weak_ptr<MenuDialogPanel> weakPanel = panel;
	panel->initialize(spec, dialogScreen);
	scrim->onCancelPressed = [weakPanel]() {
		inputLoseFocus();
		if (auto strongPanel = weakPanel.lock())
		{
			strongPanel->finish(false);
		}
	};
	if (over)
	{
		widgRegisterOverlayScreenOnTopOfScreen(dialogScreen, over);
	}
	else
	{
		widgRegisterOverlayScreen(dialogScreen, 1000);
	}
	return dialogScreen;
}

void menuCloseDialog(const std::shared_ptr<W_SCREEN> &dialogScreen)
{
	if (dialogScreen)
	{
		widgRemoveOverlayScreen(dialogScreen);
	}
}
