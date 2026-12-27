/*
 * InstrumentBuilder.h - compiles instruments written in Faust
 *
 * This file is part of LMMS-IA, a patch for LMMS - https://lmms.io
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef INSTRUMENT_BUILDER_H
#define INSTRUMENT_BUILDER_H

#include <QStringList>


//! Turns a .dsp into an LV2 instrument in ~/.lv2. It plays a few notes before installing
//! it, so that one that is silent or dangerously loud never reaches an open song.
class InstrumentBuilder
{
public:
	static int commandLine( const QStringList & files );
} ;


#endif
