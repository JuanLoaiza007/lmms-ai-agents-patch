/*
 * ModularProject.h - a project stored as a short .mmp index plus JSON parts
 *
 * This file is part of LMMS-IA, a patch for LMMS - https://lmms.io
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef MODULAR_PROJECT_H
#define MODULAR_PROJECT_H

#include <QDomDocument>
#include <QMap>
#include <QStringList>


//! Converts between the DOM LMMS works with and the parts of a modular project.
//!
//! What a person or an agent edits goes to readable JSON. The rest stays, as LMMS
//! wrote it, in internal/*.xml with a "@" where each JSON value belongs. Every part is
//! rebuilt and compared before it is written; one that would lose something is kept
//! whole as XML instead.
class ModularProject
{
public:
	//! Relative path -> content. "song.json" lists the tracks and beats in order.
	typedef QMap<QString, QByteArray> Parts;

	//! Files of the tracks of the song and of the beat/bassline editor, in order
	struct Names
	{
		QStringList tracks;
		QStringList drums;
	} ;

	static const int FormatVersion = 2;	// 2 added "file"; 1 is still read

	static bool isIndex( const QDomDocument & doc );
	static QString partsDir( const QString & projectFile, const QDomDocument & index );
	static QString defaultPartsDir( const QString & projectFile );
	static QByteArray indexFor( const QString & projectFile );

	//! names keeps the files tracks already have, so that renaming one moves nothing
	static Parts split( const QDomDocument & project, const Names & names = Names() );
	static QDomDocument join( const Parts & parts, QStringList & errors );
	static Names names( const Parts & parts );
	//! For a song about to be played: its LV2 instruments may have been rebuilt since
	static void refit( const QDomDocument & project );

	static Parts readParts( const QString & dir );
	//! Writes only the parts that differ, each one atomically
	static bool writeParts( const QString & dir, const Parts & parts, QString & error );

	//! What each side had when they last agreed, and what it has now. The two bases say
	//! the same but LMMS writes some values its own way once it has loaded them.
	struct Sides
	{
		Parts baseMine;
		Parts mine;
		Parts baseTheirs;
		Parts theirs;
	} ;

	//! Keeps what each side changed. Where both changed the same thing mine stays,
	//! unless preferTheirs, and the place is added to conflicts.
	static Parts merge( const Sides & sides, QStringList & conflicts, bool preferTheirs = false );

	//! What differs between two projects, ignoring how it is written; empty if nothing
	static QString difference( const QDomElement & a, const QDomElement & b,
							const QString & where = QString() );

	//! split, join, check and sync; returns the exit code
	static bool isCommand( const QString & action );
	static int commandLine( const QString & action, const QStringList & arguments );
} ;


#endif
