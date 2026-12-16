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


/** @file
 *  The device's own network link (see networklink.h)
 */

#include "networklink.h"

#include "lib/framework/frame.h"
#include "lib/framework/wzapp.h"

#if defined(__ANDROID__)
#include "lib/framework/wzandroid.h"
#endif

static const uint32_t SAMPLE_INTERVAL = 500;
static const uint32_t WEAK_AFTER = 5000;
static const uint32_t STRONG_AFTER = 10000;

struct LinkReading
{
	bool wifi = false;
	bool weakWiFi = false;
	bool mobile = false;
	uint32_t weakChangedMs = 0; ///< since the network became or stopped being weak Wi-Fi
};

#if defined(__ANDROID__)

static LinkReading readLink()
{
	LinkReading reading;
	const int link = wzAndroidNetworkLink(reading.weakChangedMs);
	if (link < 0)
	{
		return reading;
	}
	reading.wifi = link / 2 == 1;
	reading.weakWiFi = reading.wifi && link % 2 == 1;
	reading.mobile = link / 2 == 2;
	return reading;
}

#else

static LinkReading readLink()
{
	return LinkReading();
}

#endif

static WzNetworkLinkHint hint = WzNetworkLinkHint::None;
static uint32_t weakWiFiEpisode = 0;
static uint32_t lastSample = 0;
static bool sampled = false;

static void sample()
{
	const uint32_t now = wzGetTicks();
	if (sampled && now - lastSample < SAMPLE_INTERVAL)
	{
		return;
	}
	sampled = true;
	lastSample = now;
	const LinkReading reading = readLink();

	bool weak = hint == WzNetworkLinkHint::WeakWiFi && reading.wifi;
	if (reading.weakWiFi && reading.weakChangedMs >= WEAK_AFTER && !weak)
	{
		weak = true;
		++weakWiFiEpisode;
	}
	else if (!reading.weakWiFi && reading.weakChangedMs >= STRONG_AFTER)
	{
		weak = false;
	}
	hint = weak ? WzNetworkLinkHint::WeakWiFi : (reading.mobile ? WzNetworkLinkHint::Mobile : WzNetworkLinkHint::None);
}

WzNetworkLinkHint wzNetworkLinkHint()
{
	sample();
	return hint;
}

uint32_t wzNetworkLinkWeakWiFiEpisode()
{
	sample();
	return weakWiFiEpisode;
}
